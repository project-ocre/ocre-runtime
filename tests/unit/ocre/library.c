/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Initialization, runtime engines and contexts, as defined in <ocre/library.h> and <ocre/runtime/vtable.h> */

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/platform/config.h>
#include <ocre/runtime/wamr/wasip1.h>

#include "ocre.h"
#include "util/string_array.h"

#include "capture.h"
#include "ocre_fixture.h"

/* Some systems, such as Zephyr, have no locks for files. There, the lock always succeeds. */
static bool without_file_locks;

int __real_ocre_platform_lock_directory(const char *path, bool shared);

int __wrap_ocre_platform_lock_directory(const char *path, bool shared)
{
	if (!without_file_locks) {
		return __real_ocre_platform_lock_directory(path, shared);
	}

#ifdef __ZEPHYR__
	return INT_MAX; /* Nobody has this one, so to unlock it does nothing */
#else
	return open("/dev/null", O_RDONLY);
#endif
}

/* An additional runtime engine that counts the calls. The containers are not used. */

static int extra_init_count;
static int extra_deinit_count;

static int extra_init(void)
{
	extra_init_count++;
	return 0;
}

static int extra_deinit(void)
{
	extra_deinit_count++;
	return 0;
}

static const struct ocre_runtime_vtable extra_vtable = {
	.runtime_name = "fake/extra",
	.init = extra_init,
	.deinit = extra_deinit,
};

static const struct ocre_runtime_vtable same_name_vtable = {
	.runtime_name = "fake/extra",
	.init = extra_init,
	.deinit = extra_deinit,
};

static const struct ocre_runtime_vtable default_name_vtable = {
	.runtime_name = "wamr/wasip1",
	.init = extra_init,
	.deinit = extra_deinit,
};

void setUp(void)
{
	extra_init_count = 0;
	extra_deinit_count = 0;
	without_file_locks = false;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	ocre_fixture_tear_down();
	TEST_ASSERT_EQUAL_INT(extra_init_count, extra_deinit_count);
}

/* Undo the initialization of setUp() */
static void deinitialize(void)
{
	ocre_deinitialize();
	context = NULL;
	fake_runtime_reset();
}

/* Initialize */

static void test_initialize_default_runtime(void)
{
	deinitialize();

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	TEST_ASSERT_EQUAL_INT(1, fake.init_count);
	TEST_ASSERT_EQUAL_INT(0, fake.deinit_count);

	ocre_deinitialize();
	TEST_ASSERT_EQUAL_INT(1, fake.init_count);
	TEST_ASSERT_EQUAL_INT(1, fake.deinit_count);
}

static void test_initialize_additional_runtimes(void)
{
	const struct ocre_runtime_vtable *const runtimes[] = {&extra_vtable, &fake_minimal_vtable, NULL};

	deinitialize();

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(runtimes));
	TEST_ASSERT_EQUAL_INT(1, fake.init_count);
	TEST_ASSERT_EQUAL_INT(1, extra_init_count);
	TEST_ASSERT_EQUAL_INT(0, extra_deinit_count);

	ocre_deinitialize();
	TEST_ASSERT_EQUAL_INT(1, fake.deinit_count);
	TEST_ASSERT_EQUAL_INT(1, extra_deinit_count);
}

/* Which one runs a program, if nobody has given a name */
static void test_choose_runtime(void)
{
	static const char *const second_platforms[] = {"wasip1/arm64", "wasip1/wasm", NULL};
	static const char *const third_platforms[] = {"wasip1/arm64", "test/script", NULL};
	const struct ocre_runtime_vtable second = {
		.runtime_name = "second", .platforms = second_platforms, .aot = "second-1"};
	const struct ocre_runtime_vtable third = {
		.runtime_name = "third", .platforms = third_platforms, .aot = "third-1"};
	const struct ocre_runtime_vtable script = {.runtime_name = "script", .platforms = third_platforms};
	const struct ocre_runtime_vtable *const runtimes[] = {&fake_minimal_vtable, &second, &third, &script, NULL};
	struct ocre_error error = {0};
	char **platforms;
	char **formats;

	deinitialize();

	/* The included one is always there. A process that only loads images does not start it. */

	TEST_ASSERT_EQUAL_PTR(&ocre_wamr_vtable, ocre_get_runtime("wamr/wasip1"));
	TEST_ASSERT_EQUAL_PTR(&ocre_wamr_vtable, ocre_choose_runtime("wasip1/wasm", NULL, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_get_platforms(&platforms, &formats));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm/lime1", platforms[0]);
	ocre_util_string_array_free(platforms);
	ocre_util_string_array_free(formats);

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(runtimes));

	/* The first one that has it. The one without a list only runs what is for its name. */

	TEST_ASSERT_EQUAL_PTR(&ocre_wamr_vtable, ocre_choose_runtime("wasip1/wasm", NULL, &error));
	TEST_ASSERT_EQUAL_PTR(&second, ocre_choose_runtime("wasip1/arm64", "second-1", &error));
	TEST_ASSERT_EQUAL_PTR(&third, ocre_choose_runtime("wasip1/arm64", "third-1", &error));
	TEST_ASSERT_EQUAL_PTR(&third, ocre_choose_runtime("test/script", NULL, &error));
	TEST_ASSERT_NULL(error.text);

	TEST_ASSERT_NULL(ocre_choose_runtime("wasip1/arm64", "third-2", &error));
	TEST_ASSERT_EQUAL_STRING("The program is compiled for 'third-2', and this Ocre runs 'second-1, third-1'. "
				 "Compile it again with the compiler of this version",
				 error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_NULL(ocre_choose_runtime("linux/arm64", NULL, &error));
	TEST_ASSERT_EQUAL_STRING("The image has linux/arm64. Ocre runs: wasip1/wasm/lime1, wasip1/wasm, "
				 "wasip1/arm64, wasip1/wasm, wasip1/arm64, test/script, wasip1/arm64, test/script",
				 error.text);
	ocre_error_clear(&error);

	TEST_ASSERT_EQUAL_INT(0, ocre_get_platforms(&platforms, &formats));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm/lime1", platforms[0]);
	TEST_ASSERT_EQUAL_STRING("test/script", platforms[7]);
	TEST_ASSERT_NULL(platforms[8]);
	TEST_ASSERT_EQUAL_STRING("third-1", formats[1]);
	TEST_ASSERT_NULL(formats[2]);
	ocre_util_string_array_free(platforms);
	ocre_util_string_array_free(formats);

	ocre_deinitialize();
}

/* One runtime engine has the platform, and another one the format */
static void test_choose_runtime_for_a_pair(void)
{
	static const char *const first_platforms[] = {"wasip1/amd64", NULL};
	static const char *const second_platforms[] = {"wasip1/arm64", NULL};
	const struct ocre_runtime_vtable first = {
		.runtime_name = "first", .platforms = first_platforms, .aot = "first-1"};
	const struct ocre_runtime_vtable second = {
		.runtime_name = "second", .platforms = second_platforms, .aot = "second-1"};
	const struct ocre_runtime_vtable *const runtimes[] = {&first, &second, NULL};
	struct ocre_error error = {0};

	deinitialize();
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(runtimes));
	TEST_ASSERT_NULL(ocre_choose_runtime("wasip1/amd64", "second-1", &error));
	TEST_ASSERT_EQUAL_STRING("No runtime engine runs 'wasip1/amd64' together with 'second-1'", error.text);
	ocre_error_clear(&error);
	ocre_deinitialize();
}

static void test_initialize_again(void)
{
	deinitialize();

	for (int i = 1; i <= 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
		TEST_ASSERT_EQUAL_INT(i, fake.init_count);

		context = ocre_create_context(tmp_dir, NULL);
		TEST_ASSERT_NOT_NULL(context);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
		start_container("c");

		ocre_deinitialize();
		TEST_ASSERT_EQUAL_INT(i, fake.deinit_count);
	}
}

static void test_initialize_repeated_name_fails(void)
{
	const struct ocre_runtime_vtable *const same_name[] = {&extra_vtable, &same_name_vtable, NULL};
	const struct ocre_runtime_vtable *const same_vtable[] = {&extra_vtable, &extra_vtable, NULL};
	const struct ocre_runtime_vtable *const default_name[] = {&default_name_vtable, NULL};

	deinitialize();

	TEST_ASSERT_NOT_EQUAL(0, ocre_initialize(same_name));
	TEST_ASSERT_NOT_EQUAL(0, ocre_initialize(same_vtable));
	TEST_ASSERT_NOT_EQUAL(0, ocre_initialize(default_name));

	/* Nothing can stay initialized */

	TEST_ASSERT_EQUAL_INT(fake.init_count, fake.deinit_count);
	TEST_ASSERT_EQUAL_INT(extra_init_count, extra_deinit_count);

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
}

static void test_initialize_failure_in_a_runtime(void)
{
	deinitialize();

	fake.init_result = -1;
	capture_start();
	const int rc = ocre_initialize(NULL);
	capture_stop();
	fake.init_result = 0;

	TEST_ASSERT_NOT_EQUAL(0, rc);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, CAPTURED_ERROR("Failed to initialize 'wamr/wasip1'")),
				     captured_stderr);

	/* It can be fixed later */

	fake_runtime_reset();
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
}

static void test_initialize_without_memory(void)
{
	const struct ocre_runtime_vtable *const runtimes[] = {&extra_vtable, &fake_minimal_vtable, NULL};

	deinitialize();

	for (int n = 1;; n++) {
		fail_alloc_start(n);
		int result = ocre_initialize(runtimes);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT(0, result);
			TEST_ASSERT_GREATER_THAN_INT(3, n);
			break;
		}

		TEST_ASSERT_NOT_EQUAL(0, result);
		TEST_ASSERT_EQUAL_INT(0, fake.init_count);
		TEST_ASSERT_EQUAL_INT(0, extra_init_count);
	}
}

static void test_deinitialize_ignores_errors(void)
{
	const struct ocre_runtime_vtable *const runtimes[] = {&extra_vtable, NULL};

	deinitialize();

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(runtimes));
	fake.deinit_result = -1;
	capture_start();
	ocre_deinitialize();
	capture_stop();
	fake.deinit_result = 0;

	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, CAPTURED_ERROR("Failed to deinitialize 'wamr/wasip1'")),
				     captured_stderr);

	TEST_ASSERT_EQUAL_INT(1, fake.deinit_count);
	TEST_ASSERT_EQUAL_INT(1, extra_deinit_count);
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
}

static void test_deinitialize_destroys_everything(void)
{
	tmp_mkdir("other");
	TEST_ASSERT_NOT_NULL(ocre_create_context(tmp_path("other"), NULL));

	create_container("created");
	start_container("running");
	const struct fake_container *running = fake_last();

	ocre_deinitialize();

	/* If the thread of the container is slow, it is killed again */

	TEST_ASSERT_GREATER_THAN_INT(0, running->killed);
	TEST_ASSERT_EQUAL_INT(2, fake.count);
	TEST_ASSERT_EQUAL_INT(1, fake.containers[0].destroyed);
	TEST_ASSERT_EQUAL_INT(1, fake.containers[1].destroyed);

	/* The working directories are not in use anymore */

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	TEST_ASSERT_NOT_NULL(ocre_create_context(tmp_dir, NULL));
	TEST_ASSERT_NOT_NULL(ocre_create_context(tmp_path("other"), NULL));
}

/* Contexts */

static void test_context_creates_directories(void)
{
	struct ocre_context *other = ocre_create_context(tmp_path("new"), NULL);
	TEST_ASSERT_NOT_NULL(other);

	TEST_ASSERT_EQUAL_STRING(tmp_path("new"), ocre_context_get_working_directory(other));
	TEST_ASSERT_TRUE(tmp_exists("new/images"));
	TEST_ASSERT_TRUE(tmp_exists("new/containers"));
}

static void test_context_default_directory(void)
{
	struct stat st;
	char path[256];
	char name[] = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;

#ifndef OCRE_TEST_BOARD_DIRECTORY
	/* Here it is relative. On the boards, it is an absolute path. */

	char old_directory[4096];

	TEST_ASSERT_NOT_NULL(getcwd(old_directory, sizeof(old_directory)));
	TEST_ASSERT_EQUAL_INT(0, chdir(tmp_dir));
#endif

	/* Some of them can already be there */

	for (char *end = strchr(name + 1, '/'); end; end = strchr(end + 1, '/')) {
		*end = '\0';
		(void)mkdir(name, 0755);
		*end = '/';
	}

	(void)mkdir(name, 0755);

	const struct ocre_context *other = ocre_create_context(NULL, NULL);

	snprintf(path, sizeof(path), "%s/containers", CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY);
	const int rc = stat(path, &st);

#ifndef OCRE_TEST_BOARD_DIRECTORY
	TEST_ASSERT_EQUAL_INT(0, chdir(old_directory));
#endif

	TEST_ASSERT_NOT_NULL(other);
	TEST_ASSERT_EQUAL_STRING(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY, ocre_context_get_working_directory(other));
	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_TRUE(S_ISDIR(st.st_mode));
}

/* Containers do not survive a restart, but images do */
static void test_context_removes_old_containers(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));

	tmp_mkdir("containers/old");
	tmp_mkdir("containers/old/dir");
	tmp_write("containers/old/dir/file", "x", 1);
	tmp_write("containers/file", "x", 1);

	/* These were saved, the second one before its name was refused. The third one was about to be removed. */

	tmp_mkdir("containers/saved");
	tmp_write("containers/saved/config", "image=a", 8);
	tmp_mkdir("containers/-n");
	tmp_write("containers/-n/config", "image=a", 8);
	tmp_mkdir("containers/.removed");
	tmp_write("containers/.removed/config", "image=a", 8);

	tmp_write("images/image.wasm", "x", 1);
	tmp_write("something", "x", 1);

	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);

	TEST_ASSERT_FALSE(tmp_exists("containers/old"));
	TEST_ASSERT_FALSE(tmp_exists("containers/file"));
	TEST_ASSERT_TRUE(tmp_exists("containers/saved/config"));
	TEST_ASSERT_TRUE(tmp_exists("containers/-n/config"));
	TEST_ASSERT_FALSE(tmp_exists("containers/.removed"));
	TEST_ASSERT_TRUE(tmp_exists("images/image.wasm"));
	TEST_ASSERT_TRUE(tmp_exists("something"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

static void test_context_same_directory_fails(void)
{
	create_container("c");

	TEST_ASSERT_NULL(ocre_create_context(tmp_dir, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Destroy and try again */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* The same directory can be written in other ways */
static void test_context_same_directory_without_file_locks(void)
{
	char path[512];

	snprintf(path, sizeof(path), "%s/a", tmp_dir);
	struct ocre_context *first = ocre_create_context(path, NULL);
	TEST_ASSERT_NOT_NULL(first);

	without_file_locks = true;

	snprintf(path, sizeof(path), "%s/a/", tmp_dir);
	const struct ocre_context *slash = ocre_create_context(path, NULL);
	snprintf(path, sizeof(path), "/%s//a//", tmp_dir);
	const struct ocre_context *slashes = ocre_create_context(path, NULL);
	snprintf(path, sizeof(path), "/.%s/./a/.", tmp_dir);
	const struct ocre_context *dots = ocre_create_context(path, NULL);

	/* These only begin in the same way */

	snprintf(path, sizeof(path), "%s/a/b", tmp_dir);
	struct ocre_context *inside = ocre_create_context(path, NULL);
	snprintf(path, sizeof(path), "%s/a.", tmp_dir);
	struct ocre_context *longer = ocre_create_context(path, NULL);

	without_file_locks = false;

	TEST_ASSERT_NULL(slash);
	TEST_ASSERT_NULL(slashes);
	TEST_ASSERT_NULL(dots);
	TEST_ASSERT_NOT_NULL(inside);
	TEST_ASSERT_NOT_NULL(longer);
}

static void test_context_invalid_directory_fails(void)
{
	tmp_write("file", "x", 1);
	tmp_mkdir("a");
	tmp_write("a/containers", "x", 1);
	tmp_mkdir("b");
	tmp_write("b/images", "x", 1);

	TEST_ASSERT_NULL(ocre_create_context(tmp_path("file"), NULL));
	TEST_ASSERT_NULL(ocre_create_context(tmp_path("a"), NULL));
	TEST_ASSERT_NULL(ocre_create_context(tmp_path("b"), NULL));
	TEST_ASSERT_NULL(ocre_create_context(tmp_path("missing/dir"), NULL));
	TEST_ASSERT_NULL(ocre_create_context("", NULL));
}

static void test_contexts_are_independent(void)
{
	tmp_mkdir("other");
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	TEST_ASSERT_NOT_NULL(other);
	TEST_ASSERT_NOT_EQUAL(context, other);
	store_image(tmp_path("other"), "image.wasm", NULL);

	struct ocre_container *first = start_container("same");
	struct fake_container *f_first = fake_last();

	struct ocre_container *second = ocre_context_create_container(other, "image.wasm", "same", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(second);
	TEST_ASSERT_EQUAL_STRING_LEN(tmp_path("other/images/layers/"), fake_last()->image_path,
				     strlen(tmp_path("other/images/layers/")));

	TEST_ASSERT_EQUAL_PTR(first, ocre_context_get_container_by_id(context, "same", NULL));
	TEST_ASSERT_EQUAL_PTR(second, ocre_context_get_container_by_id(other, "same", NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(other));

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
	ASSERT_STATUS(RUNNING, first);
	TEST_ASSERT_EQUAL_INT(0, f_first->killed);

	finish_container(first, f_first);
}

static void test_destroy_context_with_containers(void)
{
	create_container("created");
	start_container("running1");
	start_container("running2");
	struct ocre_container *stopped = start_container("stopped");
	finish_container(stopped, fake_last());

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));

	TEST_ASSERT_EQUAL_INT(4, fake.count);
	TEST_ASSERT_EQUAL_INT(0, fake.containers[0].killed);
	TEST_ASSERT_GREATER_THAN_INT(0, fake.containers[1].killed);
	TEST_ASSERT_GREATER_THAN_INT(0, fake.containers[2].killed);
	TEST_ASSERT_EQUAL_INT(0, fake.containers[3].killed);

	for (int i = 0; i < fake.count; i++) {
		TEST_ASSERT_EQUAL_INT(1, fake.containers[i].destroyed);
	}
}

static void test_destroy_context_removes_files(void)
{
	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities};

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL));
	TEST_ASSERT_TRUE(tmp_exists("containers/c"));

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
	TEST_ASSERT_TRUE(tmp_exists("images"));
}

static void test_destroy_context_null_fails(void)
{
	TEST_ASSERT_NOT_EQUAL(0, ocre_destroy_context(NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
}

/* Each of them needs a stack, and so does its container */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define THREADS 3
#else
#define THREADS 4
#endif

static int context_worker(void *arg)
{
	char directory[128]; /* On a board, all the threads share the memory of tmp_path() */

	snprintf(directory, sizeof(directory), "%s/%s", tmp_dir, (const char *)arg);

	for (int i = 0; i < CONTAINER_ROUNDS(25 * THREADS) / THREADS; i++) {
		struct ocre_context *other = ocre_create_context(directory, NULL);
		if (!other || strcmp(ocre_context_get_working_directory(other), directory)) {
			return -1;
		}

		store_image(directory, "image", NULL);

		struct ocre_container *container = ocre_context_create_container(other, "image", "c", true, NULL, NULL);
		if (!container || ocre_container_start(container, NULL) || ocre_destroy_context(other)) {
			return -1;
		}
	}

	return 0;
}

static void test_contexts_in_threads(void)
{
	static const char *const names[] = {"a", "b", "c", "d"};
	struct worker workers[THREADS];

	for (int i = 0; i < THREADS; i++) {
		worker_start(&workers[i], context_worker, (void *)names[i]);
	}

	for (int i = 0; i < THREADS; i++) {
		TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[i]));
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_initialize_default_runtime);
	RUN_TEST(test_initialize_additional_runtimes);
	RUN_TEST(test_choose_runtime);
	RUN_TEST(test_choose_runtime_for_a_pair);
	RUN_TEST(test_initialize_again);
	RUN_TEST(test_initialize_repeated_name_fails);
	RUN_TEST(test_initialize_failure_in_a_runtime);
	RUN_TEST(test_initialize_without_memory);
	RUN_TEST(test_deinitialize_ignores_errors);
	RUN_TEST(test_deinitialize_destroys_everything);
	RUN_TEST(test_context_creates_directories);
	RUN_TEST(test_context_default_directory);
	RUN_TEST(test_context_removes_old_containers);
	RUN_TEST(test_context_same_directory_fails);
	RUN_TEST(test_context_same_directory_without_file_locks);
	RUN_TEST(test_context_invalid_directory_fails);
	RUN_TEST(test_contexts_are_independent);
	RUN_TEST(test_destroy_context_with_containers);
	RUN_TEST(test_destroy_context_removes_files);
	RUN_TEST(test_destroy_context_null_fails);
	RUN_TEST(test_contexts_in_threads);
	return UNITY_END();
}
