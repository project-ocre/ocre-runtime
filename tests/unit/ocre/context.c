/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Containers in a context, as defined in <ocre/context.h> and docs/how-it-works/StateInformation.md */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "container.h"
#include "container_config.h"
#include "context.h"
#include "fail_alloc.h"
#include "ocre.h"

#include "ocre_fixture.h"
#include "skipped.h"

int __real_ocre_platform_random(void *buffer, size_t size);
int __real_pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr);
int __real_pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr);
int __real_sem_init(sem_t *sem, int pshared, unsigned int value);
int __real_pthread_mutex_destroy(pthread_mutex_t *mutex);
int __real_pthread_cond_destroy(pthread_cond_t *cond);
int __real_sem_destroy(sem_t *sem);

/* Mutexes, conditions and semaphores that were initialized and not destroyed. Some systems have a fixed number of them.
 */
static int objects = 0;

static int count(int rc, int change)
{
	if (!rc) {
		__atomic_add_fetch(&objects, change, __ATOMIC_SEQ_CST);
	}

	return rc;
}

/* Name of the function that fails, or NULL */
static const char *failing_function = NULL;
static int failures = 0;

static bool fails(const char *name)
{
	if (!failing_function || strcmp(failing_function, name)) {
		return false;
	}

	failures++;

	return true;
}

int __wrap_pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
	return fails("pthread_mutex_init") ? ENOMEM : count(__real_pthread_mutex_init(mutex, attr), 1);
}

int __wrap_pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
	return fails("pthread_cond_init") ? ENOMEM : count(__real_pthread_cond_init(cond, attr), 1);
}

int __wrap_sem_init(sem_t *sem, int pshared, unsigned int value)
{
	if (fails("sem_init")) {
		errno = ENOSPC;
		return -1;
	}

	return count(__real_sem_init(sem, pshared, value), 1);
}

int __wrap_pthread_mutex_destroy(pthread_mutex_t *mutex)
{
	return count(__real_pthread_mutex_destroy(mutex), -1);
}

int __wrap_pthread_cond_destroy(pthread_cond_t *cond)
{
	return count(__real_pthread_cond_destroy(cond), -1);
}

int __wrap_sem_destroy(sem_t *sem)
{
	return count(__real_sem_destroy(sem), -1);
}

/* The first calls of ocre_platform_random() return the same numbers */
static int constant_random_calls = 0;

int __wrap_ocre_platform_random(void *buffer, size_t size)
{
	if (fails("ocre_platform_random")) {
		return -1;
	}

	if (constant_random_calls > 0) {
		constant_random_calls--;
		memset(buffer, 0x5a, size);
		return 0;
	}

	return __real_ocre_platform_random(buffer, size);
}

void setUp(void)
{
	constant_random_calls = 0;
	failing_function = NULL;
	failures = 0;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	ocre_fixture_tear_down();
}

static struct ocre_container *create_with_args(const char *id, const struct ocre_container_args *args)
{
	return ocre_context_create_container(context, "image.wasm", id, true, args, NULL);
}

static struct ocre_container *create_with_filesystem(const char *id)
{
	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities};

	return create_with_args(id, &args);
}

static void assert_count(int expected)
{
	TEST_ASSERT_EQUAL_INT(expected, ocre_context_get_container_count(context));
}

/* Where the newest container writes to, if the caller did not choose it */
static void assert_default_outputs(void)
{
#ifdef OCRE_TEST_BOARD_DIRECTORY
	/* Here, this is the log of the container, which also gives it to the other two. Check container_log.c. */

	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, fake_last()->fds[1]);
	TEST_ASSERT_GREATER_THAN_INT(fake_last()->fds[1], fake_last()->fds[2]);
#else
	TEST_ASSERT_EQUAL_INT(STDOUT_FILENO, fake_last()->fds[1]);
	TEST_ASSERT_EQUAL_INT(STDERR_FILENO, fake_last()->fds[2]);
#endif
}

/* The input of the program, if it is not for a detached container */
static void assert_default_input(const struct fake_container *f)
{
#ifdef CONFIG_OCRE_CONTAINER_INPUT
	/* Each container has its own copy, so that ocre_container_set_input() can change it. Check container_log.c. */

	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, f->fds[0]);
#else
	TEST_ASSERT_EQUAL_INT(STDIN_FILENO, f->fds[0]);
#endif
}

/* Create */

static void test_create_defaults(void)
{
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", "my-id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	const struct fake_container *f = fake_last();
	TEST_ASSERT_EQUAL_STRING("my-id", f->id);
	TEST_ASSERT_EQUAL_STRING(stored_program("image.wasm"), f->image_path);
	TEST_ASSERT_EQUAL_STRING(ocre_context_get_working_directory(context), f->context_workdir);
	TEST_ASSERT_EQUAL_STRING("", f->capabilities);
	TEST_ASSERT_EQUAL_STRING("", f->devices);
	assert_default_outputs();

	/* A negative number is the same as 0 */

	const struct ocre_container_args args = {.stdin_fd = -1, .stdout_fd = -1, .stderr_fd = -1};
	struct ocre_container *other =
		ocre_context_create_container(context, "image.wasm", "other", false, &args, NULL);
	TEST_ASSERT_NOT_NULL(other);
	assert_default_outputs();

	/* They only get their input when they run */

	fake.exit_at_once = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(other, NULL));
	assert_default_input(f);
	assert_default_input(fake_last());

	TEST_ASSERT_EQUAL_STRING("my-id", ocre_container_get_id(container));
	TEST_ASSERT_EQUAL_STRING("image.wasm", ocre_container_get_image(container));
	TEST_ASSERT_FALSE(ocre_container_is_detached(container));
	TEST_ASSERT_FALSE(tmp_exists("containers/my-id"));
}

#ifndef __ZEPHYR__
/* The input of the program is not for them. The next test is about a file descriptor of the caller. */
static void test_input_of_detached_containers(void)
{
	char data[8];
	int input[2];
	const int fds = count_open_fds();
	const int saved = dup(STDIN_FILENO);

	TEST_ASSERT_EQUAL_INT(0, pipe(input));
	TEST_ASSERT_EQUAL_INT(0, fcntl(input[0], F_SETFL, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(5, write(input[1], "input", 5));
	TEST_ASSERT_EQUAL_INT(STDIN_FILENO, dup2(input[0], STDIN_FILENO));

	ssize_t len[2] = {-1, -1};

#ifdef OCRE_TEST_BOARD_DIRECTORY
	/* Somebody can attach to the second one and type, so its input has no end. Check container_log.c. */

	const int count = 1;

	len[1] = 0;
#else
	const int count = 2;
#endif

	for (int i = 0; i < count; i++) {
		const struct ocre_container_args args = {.interactive = i, .stdin_fd = -i};
		struct ocre_container *container = create_with_args("c", &args);

		if (container && !ocre_container_start(container, NULL)) {
			len[i] = read(fake_last()->fds[0], data, sizeof(data));
			fake_exit(fake_last(), 0);
			ocre_container_wait(container, NULL, -1, NULL);
			ocre_context_remove_container(context, container, NULL);
		}
	}

	const ssize_t left = read(STDIN_FILENO, data, sizeof(data));

	dup2(saved, STDIN_FILENO);
	close(saved);
	close(input[0]);
	close(input[1]);

	/* They found the end, and everything is still there for the program */

	TEST_ASSERT_EQUAL_INT(0, len[0]);
	TEST_ASSERT_EQUAL_INT(0, len[1]);
	TEST_ASSERT_EQUAL_INT(5, left);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}
#else
SKIPPED_TEST(test_input_of_detached_containers, "There is no dup2(), and the input of the program is always at its end")
#endif

static void test_create_with_everything(void)
{
	char arg[] = "arg 1";
	char env[] = "VAR=value";
	const char *argv[] = {arg, "", "--arg3", NULL};
	const char *envp[] = {env, "EMPTY=", NULL};
	const char *capabilities[] = {"networking", "filesystem", "my:capability", NULL};
	char expected[512];
	const char *mounts[] = {OTHER_HOST_DIRECTORY ":/dev", HOST_DIRECTORY ":/a/b:ro", NULL};
	const char *devices[] = {"/dev/null=null", "/a=x,y=z", NULL};
	const struct ocre_container_args args = {
		.argv = argv,
		.envp = envp,
		.capabilities = capabilities,
		.mounts = mounts,
		.devices = devices,
		.stdin_fd = 10,
		.stdout_fd = 11,
		.stderr_fd = 12,
	};

	store_image(tmp_dir, "a_b-c.0", NULL);

	struct ocre_container *container = ocre_context_create_container(context, "a_b-c.0", "id", true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_TRUE(ocre_container_is_detached(container));

	/* The caller can reuse its strings after this. The runtime engine keeps using what it got. */

	memset(arg, 'x', strlen(arg));
	memset(env, 'x', strlen(env));
	memset(argv, 0, sizeof(argv));
	memset(envp, 0, sizeof(envp));

	const struct fake_container *f = fake_last();
	TEST_ASSERT_EQUAL_STRING("wamr/wasip1", f->runtime->runtime_name);
	TEST_ASSERT_EQUAL_STRING(stored_program("a_b-c.0"), f->image_path);
	TEST_ASSERT_EQUAL_STRING(ocre_context_get_working_directory(context), f->context_workdir);
	TEST_ASSERT_TRUE(tmp_exists("containers/id/rootfs"));
	TEST_ASSERT_EQUAL_STRING("networking filesystem my:capability", f->capabilities);
	snprintf(expected, sizeof(expected),
		 "/=bind,src=%s /dev=bind,src=" OTHER_HOST_DIRECTORY " /a/b=bind,src=" HOST_DIRECTORY
		 ",ro /dev/null=null /a=x,y=z",
		 tmp_path("containers/id/rootfs"));
	TEST_ASSERT_EQUAL_STRING(expected, f->devices);
	TEST_ASSERT_EQUAL_STRING("arg 1", f->argv[0]);
	TEST_ASSERT_EQUAL_STRING("", f->argv[1]);
	TEST_ASSERT_EQUAL_STRING("--arg3", f->argv[2]);
	TEST_ASSERT_NULL(f->argv[3]);
	TEST_ASSERT_EQUAL_STRING("VAR=value", f->envp[0]);
	TEST_ASSERT_EQUAL_STRING("EMPTY=", f->envp[1]);
	TEST_ASSERT_NULL(f->envp[2]);
	TEST_ASSERT_EQUAL_INT(11, f->fds[1]);
	TEST_ASSERT_EQUAL_INT(12, f->fds[2]);

	fake.exit_at_once = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_EXIT_CODE(0, container);
	TEST_ASSERT_EQUAL_INT(10, f->fds[0]);
}

static void test_create_uses_the_runtime_by_name(void)
{
	TEST_ASSERT_NOT_NULL(
		ocre_context_create_container(context, "image.wasm", "a", true,
					      &(const struct ocre_container_args){.runtime = "fake/minimal"}, NULL));
	TEST_ASSERT_EQUAL_PTR(&fake_minimal_vtable, fake_last()->runtime);

	TEST_ASSERT_NOT_NULL(create_container("b"));
	TEST_ASSERT_EQUAL_STRING("wamr/wasip1", fake_last()->runtime->runtime_name);

	TEST_ASSERT_NULL(ocre_context_create_container(
		context, "image.wasm", "c", true, &(const struct ocre_container_args){.runtime = "fake/none"}, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "image.wasm", "c", true,
						       &(const struct ocre_container_args){.runtime = ""}, NULL));
	assert_count(2);
}

static void test_create_rejects_invalid_names(void)
{
	static const char *const names[] = {
		"", ".", "..", ".hidden", "Upper", "with space", "a/b", "../a", "a\\b", "a:b", "a\n", "\xc3\xa9", "a*",
	};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		TEST_ASSERT_NULL_MESSAGE(create_with_args(names[i], NULL), names[i]);
		TEST_ASSERT_NULL_MESSAGE(ocre_context_create_container(context, names[i], "id", true, NULL, NULL),
					 names[i]);
	}

	TEST_ASSERT_NULL(ocre_context_create_container(context, NULL, "id", true, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(NULL, "image", "id", true, NULL, NULL));

	assert_count(0);
	TEST_ASSERT_EQUAL_INT(0, fake.count);
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* The message is what the user sees. Nothing else is told by the runtime engine. */
static void test_create_rejects_unreadable_mounts(void)
{
	int status;
	char mount[300];
	char readable[300];
	char expected[400];
	char device[300];

	/* Only the directory of the mount decides. The temporary directory is for its owner, and would also be a
	 * reason.
	 */

	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_dir, 0755));
	tmp_mkdir("private");
	tmp_mkdir("public");
	snprintf(mount, sizeof(mount), "%s:/data", tmp_path("private"));
	snprintf(readable, sizeof(readable), "%s:/data", tmp_path("public"));
	snprintf(expected, sizeof(expected), "The user 'nobody' cannot read '%s'", tmp_path("private"));
	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_path("private"), 0700));
	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_path("public"), 0755));

	const char *mounts[] = {OTHER_HOST_DIRECTORY ":/dev", mount, NULL};
	const struct ocre_container_args args = {.mounts = mounts};
	const struct ocre_container_args readable_args = {
		.mounts = (const char *[]){OTHER_HOST_DIRECTORY ":/dev", readable, NULL}};

	/* The same with a driver */

	snprintf(device, sizeof(device), "/data=bind,ro,src=%s", tmp_path("private"));

	const struct ocre_container_args device_args = {.devices = (const char *[]){device, NULL}};

	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("Only root can use more than one user");
	}

	/* Root can read everything */

	TEST_ASSERT_NOT_NULL(create_with_args("root", &args));

	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_path("images/names"), 0644));

	pid_t pid = fork();
	if (!pid) {
		if (setgid(65534) || setuid(65534)) {
			_exit(2);
		}

		struct ocre_error error;
		const bool created = ocre_context_create_container(context, "image.wasm", "id", true, &args, &error);
		const bool same = !strcmp(error.text, expected);

		ocre_error_clear(&error);

		const bool device_created =
			ocre_context_create_container(context, "image.wasm", "id", true, &device_args, &error);
		const bool same_for_device = !strcmp(error.text, expected);

		ocre_error_clear(&error);

		const bool other = create_with_args("other", &readable_args);

		_exit(!created && same && !device_created && same_for_device && other ? 0 : 1);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);
}
#else
SKIPPED_TEST(test_create_rejects_unreadable_mounts, "A board has no users")
#endif

static void test_create_rejects_invalid_mounts(void)
{
	static const char *const mounts[] = {
		"",
		"/",
		"/tmp",
		"./tmp:/tmp",
		":/tmp",
		HOST_DIRECTORY ":",
		HOST_DIRECTORY ":tmp",
		HOST_DIRECTORY ":/",
		"vol",
		"vol:",
		"vol:tmp",
		"vol:/",
		"Vol:/v",
		".v:/v",
		"..:/v",
		"a/b:/v",
		"a/../b:/v",
		"v ol:/v",
		HOST_DIRECTORY ":/:ro",
		HOST_DIRECTORY ":/v:",
		HOST_DIRECTORY ":/v:rw",
		HOST_DIRECTORY ":/v:ro:",
		HOST_DIRECTORY ":/v:ro:ro",
		HOST_DIRECTORY "::ro",
		HOST_DIRECTORY ":/.",
		HOST_DIRECTORY "://",
		HOST_DIRECTORY ":/v/..",
		"vol:/./",
		HOST_DIRECTORY ":/.:ro",
	};

	for (size_t i = 0; i < sizeof(mounts) / sizeof(mounts[0]); i++) {
		const char *two[] = {OTHER_HOST_DIRECTORY ":/dev", mounts[i], NULL};
		const struct ocre_container_args args = {.mounts = two};

		TEST_ASSERT_NULL_MESSAGE(create_with_args("id", &args), mounts[i]);
	}

	TEST_ASSERT_FALSE(tmp_exists("volumes"));

	assert_count(0);
	TEST_ASSERT_EQUAL_INT(0, fake.count);
}

static void test_create_rejects_invalid_devices(void)
{
	static const char *const devices[] = {
		"", "/", "/dev/x", "/dev/x=", "/dev/x=,a", "dev/x=null", "=null", "/x\\=y"};

	for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
		const char *two[] = {"/dev/null=null", devices[i], NULL};
		const struct ocre_container_args args = {.devices = two};

		TEST_ASSERT_NULL_MESSAGE(create_with_args("id", &args), devices[i]);
	}

	assert_count(0);
	TEST_ASSERT_EQUAL_INT(0, fake.count);
}

/* What the runtime engine gets for each mount and device */
static void test_paths_of_devices(void)
{
	static const struct {
		const char *mounts[3];
		const char *devices[3];
		const char *expected;
	} cases[] = {
		{{HOST_DIRECTORY ":/a/"}, {NULL}, "/a=bind,src=" HOST_DIRECTORY},
		{{HOST_DIRECTORY "://a/.//b/../c/."}, {NULL}, "/a/c=bind,src=" HOST_DIRECTORY},
		{{HOST_DIRECTORY ":/.a/..b/...:ro"}, {NULL}, "/.a/..b/...=bind,src=" HOST_DIRECTORY ",ro"},
		{{NULL},
		 {"//a/./b=null,x=/./", "/a/../=bind,src=" HOST_DIRECTORY},
		 "/a/b=null,x=/./ /=bind,src=" HOST_DIRECTORY},

		/* The special characters are still the same after this */

		{{NULL}, {"/a\\=b\\/c=x,y=\\,", "/a=b=c"}, "/a\\=b/c=x,y=\\, /a=b=c"},

		/* These are different paths */

		{{HOST_DIRECTORY ":/a", HOST_DIRECTORY ":/a/b"},
		 {"/a\\=bind=null", "/ab=null"},
		 "/a=bind,src=" HOST_DIRECTORY " /a/b=bind,src=" HOST_DIRECTORY " /a\\=bind=null /ab=null"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_container_args args = {
			.mounts = (const char **)cases[i].mounts,
			.devices = (const char **)cases[i].devices,
		};

		TEST_ASSERT_NOT_NULL_MESSAGE(create_with_args(NULL, &args), cases[i].expected);
		TEST_ASSERT_EQUAL_STRING(cases[i].expected, fake_last()->devices);
	}

	char mount[300], expected[300];
	const struct ocre_container_args args = {.mounts = (const char *[]){mount, NULL}};

	tmp_mkdir("=,\\");
	snprintf(mount, sizeof(mount), "%s:/a=b,c\\", tmp_path("=,\\"));
	snprintf(expected, sizeof(expected), "/a\\=b\\,c\\\\=bind,src=%s", tmp_path("\\=\\,\\\\"));
	TEST_ASSERT_NOT_NULL(create_with_args(NULL, &args));
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
}

/* The settings are complete, except for the digest of the image */
static struct ocre_container *load_config(struct ocre_context *in, const char *id,
					  const struct ocre_container_config *config, bool saved)
{
	struct ocre_container_additions additions = {0};
	struct ocre_container_config complete = *config;

	complete.image_digest = (char *)store_image(ocre_context_get_working_directory(in), "image.wasm", NULL);

	struct ocre_container *container =
		ocre_context_load_container(in, id, &complete, -1, -1, -1, saved ? NULL : &additions, NULL);

	ocre_container_additions_clear(&additions);

	return container;
}

/* It is only checked for a new container. The runtime engine finds out the rest. */
static void test_source_of_devices(void)
{
	static const struct {
		const char *mounts[2];
		const char *devices[2];
		bool valid;
	} cases[] = {
		{{"/missing:/a"}, {NULL}, false},
		{{"/missing:/a:ro"}, {NULL}, false},
		{{NULL}, {"/a=bind,src=/missing"}, false},
		{{NULL}, {"/a=bind,src=/tmp/a\\,b,ro"}, false},
#ifndef __ZEPHYR__ /* Its devices are not files */
		{{"/dev/null:/a:ro"}, {NULL}, true},
#endif
		{{NULL}, {"/a=bind,src=" HOST_DIRECTORY ",ro"}, true},
		{{NULL}, {"/a=bind,ro,src=/missing"}, false},
		{{NULL}, {"/a=bind,ro,src=" HOST_DIRECTORY}, true},
		{{NULL}, {"/a=bind"}, true},
		{{NULL}, {"/a=other,src=/missing"}, true},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_container_config config = {
			.image = "image.wasm",
			.mounts = (char **)cases[i].mounts,
			.devices = (char **)cases[i].devices,
		};
		const struct ocre_container_args args = {
			.mounts = (const char **)cases[i].mounts,
			.devices = (const char **)cases[i].devices,
		};

		TEST_ASSERT_EQUAL(cases[i].valid, create_with_args(NULL, &args) != NULL);

		/* A saved one could need a memory card that is not there yet */

		char id[] = {'a' + i, '\0'};
		char directory[32];

		snprintf(directory, sizeof(directory), "containers/%s", id);
		tmp_mkdir(directory);
		TEST_ASSERT_EQUAL(cases[i].valid, load_config(context, id, &config, false) != NULL);

		if (!cases[i].valid) {
			TEST_ASSERT_NOT_NULL(load_config(context, id, &config, true));
		}
	}
}

static void test_create_rejects_repeated_paths(void)
{
	static const struct {
		const char *mounts[3];
		const char *devices[3];
	} cases[] = {
		{{HOST_DIRECTORY ":/a", OTHER_HOST_DIRECTORY ":/a"}, {NULL}},
		{{HOST_DIRECTORY ":/a", OTHER_HOST_DIRECTORY ":/a/"}, {NULL}},
		{{HOST_DIRECTORY ":/b", OTHER_HOST_DIRECTORY ":/a/../b:ro"}, {NULL}},
		{{HOST_DIRECTORY ":/a"}, {"//a=null"}},
		{{NULL}, {"/a=null", "/a=bind,src=" HOST_DIRECTORY}},
		{{NULL}, {"/a\\=b=null", "/a\\=b=null"}},
		{{NULL}, {"/=bind,src=" HOST_DIRECTORY}},
		{{HOST_DIRECTORY ":/a/.."}, {NULL}},
		{{HOST_DIRECTORY ":/../a"}, {NULL}},
		{{NULL}, {"/a/../..=null"}},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_container_args args = {
			.capabilities = (const char *[]){"filesystem", NULL},
			.mounts = (const char **)cases[i].mounts,
			.devices = (const char **)cases[i].devices,
		};

		TEST_ASSERT_NULL(create_with_args("a", &args));
	}

	assert_count(0);
	TEST_ASSERT_EQUAL_INT(0, fake.count);
	TEST_ASSERT_FALSE(tmp_exists("containers/a"));
}

#ifndef __ZEPHYR__
/* The runtime engine needs absolute paths, but the working directory can be relative */
static void test_devices_in_relative_directory(void)
{
	char expected[512];
	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", NULL},
		.mounts = (const char *[]){"data:/data", NULL},
	};

	char cwd[256];

	/* The tests that come after this one get their directory back */

	TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));
	tmp_mkdir("relative");
	TEST_ASSERT_EQUAL_INT(0, chdir(tmp_path(".")));

	struct ocre_context *other = ocre_create_context("relative", NULL);
	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(other, "image.wasm", "a", true, &args, NULL));
	snprintf(expected, sizeof(expected), "/=bind,src=%s /data=bind,src=%s",
		 tmp_path("relative/containers/a/rootfs"), tmp_path("relative/volumes/data"));
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
	const int rc = ocre_destroy_context(other);

	TEST_ASSERT_EQUAL_INT(0, chdir(cwd));
	TEST_ASSERT_EQUAL_INT(0, rc);
}
#else
SKIPPED_TEST(test_devices_in_relative_directory, "Zephyr has no current directory, so all the paths are absolute")
#endif

static int existing; /* How often it was tried to create a directory that is already there */

int __real_mkdir(const char *path, mode_t mode);

int __wrap_mkdir(const char *path, mode_t mode)
{
	const int rc = __real_mkdir(path, mode);

	existing += rc && errno == EEXIST;

	return rc;
}

static void test_create_with_volumes(void)
{
	char expected[512];
	const char *mounts[] = {"my-vol_1.x:/a", OTHER_HOST_DIRECTORY ":/dev", "other:/b:ro", NULL};
	const struct ocre_container_args args = {.mounts = mounts};

	TEST_ASSERT_FALSE(tmp_exists("volumes"));

	struct ocre_container *container = create_with_args("a", &args);
	TEST_ASSERT_NOT_NULL(container);

	snprintf(expected, sizeof(expected), "/a=bind,src=%s /dev=bind,src=" OTHER_HOST_DIRECTORY " /b=bind,src=%s,ro",
		 tmp_path("volumes/my-vol_1.x"), tmp_path("volumes/other"));
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
	TEST_ASSERT_TRUE(tmp_exists("volumes/my-vol_1.x"));
	TEST_ASSERT_TRUE(tmp_exists("volumes/other"));

	/* The same volume can be used again, and it is never removed or modified */

	tmp_write("volumes/other/file", "abc", 3);

	existing = 0;
	TEST_ASSERT_NOT_NULL(create_with_args("b", &args));
	TEST_ASSERT_EQUAL_INT(0, existing);
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_TRUE(tmp_exists("volumes/other/file"));
}

static void test_remove_volume(void)
{
	static const char *const invalid[] = {"", ".", "..", "../images", "a/b", "data:", "missing", "file"};
	const char *mounts[] = {OTHER_HOST_DIRECTORY ":/dev", "data:/a", NULL};
	const struct ocre_container_args args = {.mounts = mounts};

	struct ocre_container *a = create_with_args("a", &args);
	struct ocre_container *b = create_with_args("b", &args);
	TEST_ASSERT_NOT_NULL(a);
	TEST_ASSERT_NOT_NULL(b);

	tmp_mkdir("volumes/data/sub");
	tmp_write("volumes/data/sub/file", "abc", 3);
	tmp_write("volumes/file", "abc", 3);

	/* Similar names are other volumes */

	tmp_mkdir("volumes/dat");
	tmp_mkdir("volumes/data2");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_volume(context, "dat", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_volume(context, "data2", NULL));
	TEST_ASSERT_FALSE(tmp_exists("volumes/dat"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/data2"));

	/* Not until no container uses it */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_volume(context, "data", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, a, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_volume(context, "data", NULL));
	TEST_ASSERT_TRUE(tmp_exists("volumes/data/sub/file"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, b, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_volume(context, "data", NULL));
	TEST_ASSERT_FALSE(tmp_exists("volumes/data"));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_volume(context, "data", NULL));

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, ocre_context_remove_volume(context, invalid[i], NULL), invalid[i]);
	}

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_volume(context, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_volume(NULL, "data", NULL));
	TEST_ASSERT_TRUE(tmp_exists("volumes/file"));
	TEST_ASSERT_TRUE(tmp_exists("images"));
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
}

static void test_remove_image(void)
{
	static const char *const invalid[] = {"", ".", "..", "../images", "a/b", "missing", "image.wasm@sha256:1"};

	store_image(tmp_dir, "image", NULL);
	tmp_write("file", "abc", 3);

	struct ocre_container *a = create_with_args("a", NULL);
	struct ocre_container *b = create_with_args("b", NULL);
	TEST_ASSERT_NOT_NULL(a);
	TEST_ASSERT_NOT_NULL(b);

	/* A similar name is another image */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "image", NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_get_images(context, "image", ignore_image, NULL, NULL));

	/* Not until no container uses it */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_image(context, "image.wasm", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, a, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_image(context, "image.wasm", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_images(context, "image.wasm", ignore_image, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, b, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "image.wasm", NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_get_images(context, "image.wasm", ignore_image, NULL, NULL));

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, ocre_context_remove_image(context, invalid[i], NULL), invalid[i]);
	}

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_image(context, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_image(NULL, "image.wasm", NULL));
	TEST_ASSERT_TRUE(tmp_exists("file"));
	TEST_ASSERT_TRUE(tmp_exists("images"));
}

static void test_create_with_bad_volume_directory(void)
{
	const char *mounts[] = {"vol:/a", NULL};
	const struct ocre_container_args args = {.mounts = mounts};

	tmp_mkdir("volumes");
	tmp_write("volumes/vol", "abc", 3);

	TEST_ASSERT_NULL(create_with_args("a", &args));
	assert_count(0);
	TEST_ASSERT_EQUAL_INT(0, fake.count);
	TEST_ASSERT_TRUE(tmp_exists("volumes/vol"));
}

/* A mount ends its source with a ':', but this is not about the working directory */
static void test_volume_in_directory_with_colon(void)
{
	char expected[512];
	const char *mounts[] = {"vol:/a", NULL};
	const struct ocre_container_args args = {.mounts = mounts};

	tmp_mkdir("a:b");

	struct ocre_context *other = ocre_create_context(tmp_path("a:b"), NULL);
	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(other, "image.wasm", "a", true, &args, NULL));
	snprintf(expected, sizeof(expected), "/a=bind,src=%s", tmp_path("a:b/volumes/vol"));
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
	TEST_ASSERT_TRUE(tmp_exists("a:b/volumes/vol"));
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
}

/* A mistake in the settings does not leave new volumes behind. But later, another container could already use them. */
static void test_volumes_of_failed_create(void)
{
	const char *old[] = {"old:/a", NULL};
	const char *mounts[] = {"old:/a", OTHER_HOST_DIRECTORY ":/dev", "new:/b", NULL};
	const char *devices[] = {"/b/.=null", NULL};

	TEST_ASSERT_NOT_NULL(create_with_args("a", &(const struct ocre_container_args){.mounts = old}));

	/* Two things are on the same path */

	TEST_ASSERT_NULL(
		create_with_args("b", &(const struct ocre_container_args){.mounts = mounts, .devices = devices}));
	TEST_ASSERT_TRUE(tmp_exists("volumes/old"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/new"));

	/* The runtime engine refuses it, for example because the image has no valid program */

	fake.create_fails = true;
	TEST_ASSERT_NULL(create_with_args("b", &(const struct ocre_container_args){.mounts = mounts}));
	fake.create_fails = false;
	TEST_ASSERT_TRUE(tmp_exists("volumes/new"));

	TEST_ASSERT_NOT_NULL(create_with_args("b", &(const struct ocre_container_args){.mounts = mounts}));
	TEST_ASSERT_TRUE(tmp_exists("volumes/new"));
}

static void test_create_same_id_fails(void)
{
	struct ocre_container *first = create_container("same");

	TEST_ASSERT_NULL(create_with_args("same", NULL));
	assert_count(1);
	TEST_ASSERT_EQUAL_PTR(first, ocre_context_get_container_by_id(context, "same", NULL));

	/* After it is removed, somebody else can use it */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, first, NULL));
	create_container("same");
	assert_count(1);
}

/* If the second one fails, it should not remove the files of the first one */
static void test_create_same_id_keeps_files(void)
{
	TEST_ASSERT_NOT_NULL(create_with_filesystem("same"));
	tmp_write("containers/same/rootfs/file", "x", 1);

	TEST_ASSERT_NULL(create_with_filesystem("same"));
	TEST_ASSERT_TRUE(tmp_exists("containers/same/rootfs/file"));
}

/* A reset leaves the directories of the containers, and the random numbers can be the same as before it */
static void test_create_random_id_ignores_old_directories(void)
{
	char old_id[16];
	char old_file[64];

	constant_random_calls = 1;
	struct ocre_container *container = create_with_filesystem(NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, constant_random_calls);
	snprintf(old_id, sizeof(old_id), "%s", ocre_container_get_id(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	snprintf(old_file, sizeof(old_file), "containers/%s", old_id);
	tmp_mkdir(old_file);
	snprintf(old_file, sizeof(old_file), "containers/%s/file", old_id);
	tmp_write(old_file, "x", 1);

	/* The first ID is the same again */

	constant_random_calls = 1;
	container = create_with_filesystem(NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, constant_random_calls);
	TEST_ASSERT_TRUE(strcmp(old_id, ocre_container_get_id(container)) != 0);
	TEST_ASSERT_TRUE(tmp_exists(old_file));
}

static void test_create_failure_in_the_runtime(void)
{
	fake.create_fails = true;
	TEST_ASSERT_NULL(create_with_filesystem("id"));
	fake.create_fails = false;

	assert_count(0);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "id", NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/id"));

	TEST_ASSERT_NOT_NULL(create_with_filesystem("id"));
}

static void test_create_without_memory(void)
{
	const char *argv[] = {"a", "b", NULL};
	const char *envp[] = {"A=1", NULL};
	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.argv = argv, .envp = envp, .capabilities = capabilities};

	/* Fail each of the allocations until there is nothing else to fail */

	int n;
	for (n = 1;; n++) {
		fail_alloc_start(n);
		const struct ocre_container *container = create_with_args(NULL, &args);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_NOT_NULL(container);
			break;
		}

		TEST_ASSERT_NULL(container);
		assert_count(0);
		TEST_ASSERT_EQUAL_INT(0, fake.count);
	}

	TEST_ASSERT_GREATER_THAN_INT(5, n);
	assert_count(1);
}

static void test_create_without_system_resources(void)
{
	static const char *const functions[] = {"pthread_mutex_init", "pthread_cond_init", "sem_init"};

	const int before = objects;

	for (int i = 0; i < 3; i++) {
		failures = 0;
		failing_function = functions[i];
		const struct ocre_container *container = create_with_filesystem("id");
		failing_function = NULL;

		TEST_ASSERT_EQUAL_INT_MESSAGE(1, failures, functions[i]);
		TEST_ASSERT_NULL_MESSAGE(container, functions[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(before, objects, functions[i]);
		assert_count(0);
		TEST_ASSERT_EQUAL_INT(0, fake.count);
		TEST_ASSERT_FALSE(tmp_exists("containers/id"));
	}

	TEST_ASSERT_NOT_NULL(create_with_filesystem("id"));
}

/* A context that cannot be created leaves nothing behind */
static void test_context_without_memory(void)
{
	const int before = objects;

	for (bool failed = true; failed;) {
		static int n = 0;

		fail_alloc_start(++n);
		struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
		failed = fail_alloc_stop();

		/* Not every allocation is needed for a context */

		TEST_ASSERT_TRUE(other || failed);

		if (other) {
			TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
		}

		TEST_ASSERT_EQUAL_INT(before, objects);
	}
}

/* Random IDs */

static void test_random_ids(void)
{
	for (int i = 0; i < CONTAINER_ROUNDS(100); i++) {
		const struct ocre_container *container = create_with_args(NULL, NULL);
		TEST_ASSERT_NOT_NULL(container);

		const char *id = ocre_container_get_id(container);
		TEST_ASSERT_TRUE(ocre_is_valid_name(id));
		TEST_ASSERT_EQUAL_STRING(id, fake_last()->id);
		TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, id, NULL));
	}

	assert_count(CONTAINER_ROUNDS(100));
}

static void test_random_id_already_in_use(void)
{
	constant_random_calls = 1000000;
	struct ocre_container *first = create_with_args(NULL, NULL);
	TEST_ASSERT_NOT_NULL(first);
	int calls = 1000000 - constant_random_calls;

	/* Now it always generates the same ID. It should give up at some point. */

	TEST_ASSERT_NULL(create_with_args(NULL, NULL));
	assert_count(1);

	/* Now only the first one is the same, so it should try again */

	constant_random_calls = calls;
	const struct ocre_container *second = create_with_args(NULL, NULL);
	TEST_ASSERT_NOT_NULL(second);
	TEST_ASSERT_EQUAL_INT(0, constant_random_calls);
	TEST_ASSERT_NOT_EQUAL(0, strcmp(ocre_container_get_id(first), ocre_container_get_id(second)));
}

static void test_random_id_failure(void)
{
	failing_function = "ocre_platform_random";
	TEST_ASSERT_NULL(create_with_args(NULL, NULL));
	failing_function = NULL;

	assert_count(0);
	TEST_ASSERT_NOT_NULL(create_with_args(NULL, NULL));
}

/* Find and list */

static void test_get_by_id(void)
{
	struct ocre_container *a = create_container("a");
	struct ocre_container *b = create_container("b");
	struct ocre_container *ab = create_container("ab");

	TEST_ASSERT_EQUAL_PTR(a, ocre_context_get_container_by_id(context, "a", NULL));
	TEST_ASSERT_EQUAL_PTR(b, ocre_context_get_container_by_id(context, "b", NULL));
	TEST_ASSERT_EQUAL_PTR(ab, ocre_context_get_container_by_id(context, "ab", NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "abc", NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "", NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(NULL, "a", NULL));
}

/* Each one is written as "id image status detached " */
static void write_container(void *arg, const struct ocre_container_info *info)
{
	char *text = arg;

	/* The context is not locked, so the callback can use it */

	TEST_ASSERT_NOT_NULL(ocre_context_get_container_by_id(context, info->id, NULL));

	sprintf(text + strlen(text), "%s %s %d %d ", info->id, info->image, info->status, info->detached);
}

static void assert_containers(const char *id, const char *expected)
{
	char text[256] = "";

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, id, write_container, text, NULL));
	TEST_ASSERT_EQUAL_STRING(expected, text);
}

static void test_get_containers(void)
{
	assert_count(0);
	assert_containers(NULL, "");

	create_container("a");

	struct ocre_container *b = create_container("b");

	create_container("c");

	/* From the oldest to the newest */

	assert_count(3);
	assert_containers(NULL, "a image.wasm 1 1 b image.wasm 1 1 c image.wasm 1 1 ");
	assert_containers("b", "b image.wasm 1 1 ");

	/* Remove the one in the middle */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, b, NULL));
	assert_count(2);
	assert_containers(NULL, "a image.wasm 1 1 c image.wasm 1 1 ");

	char text[256] = "";

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_containers(context, "b", write_container, text, NULL));
	TEST_ASSERT_EQUAL_STRING("", text);
}

static void remove_next(void *arg, const struct ocre_container_info *info)
{
	int *count = arg;

	(*count)++;

	/* The last one is removed while the first one is shown */

	if (!strcmp(info->id, "a")) {
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(
						 context, ocre_context_get_container_by_id(context, "b", NULL), NULL));
	}
}

static void test_get_containers_while_removed(void)
{
	int count = 0;

	create_container("a");
	create_container("b");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, NULL, remove_next, &count, NULL));
	TEST_ASSERT_EQUAL_INT(1, count);
	assert_count(1);
}

static void test_get_containers_without_memory(void)
{
	char text[256] = "";

	create_container("a");

	fail_alloc_start(1);
	int rc = ocre_context_get_containers(context, NULL, write_container, text, NULL);
	TEST_ASSERT_TRUE(fail_alloc_stop());

	TEST_ASSERT_LESS_THAN_INT(0, rc);
	TEST_ASSERT_EQUAL_STRING("", text);
}

static void test_null_arguments(void)
{
	char text[256] = "";
	struct ocre_container *container = create_container("a");

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_containers(NULL, NULL, write_container, text, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_containers(context, NULL, NULL, NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(NULL, container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_container_count(NULL));
	TEST_ASSERT_NULL(ocre_context_get_working_directory(NULL));
	assert_count(1);
}

/* Remove */

static void test_remove_created_and_stopped(void)
{
	struct ocre_container *created = create_container("created");
	const struct fake_container *f_created = fake_last();
	struct ocre_container *stopped = start_container("stopped");
	struct fake_container *f_stopped = fake_last();

	finish_container(stopped, f_stopped);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, created, NULL));
	TEST_ASSERT_EQUAL_INT(1, f_created->destroyed);
	TEST_ASSERT_EQUAL_INT(0, f_stopped->destroyed);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "created", NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, stopped, NULL));
	TEST_ASSERT_EQUAL_INT(1, f_stopped->destroyed);
	assert_count(0);
}

/* Nobody waited for it, so Ocre still has to clean up its thread */
static void test_remove_exited(void)
{
	struct ocre_container *container = create_container("c");

	fake.exit_at_once = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	while (ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	assert_count(0);
}

static void test_remove_running_or_paused_fails(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, container, NULL));
	ASSERT_STATUS(RUNNING, container);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, container, NULL));
	ASSERT_STATUS(PAUSED, container);

	assert_count(1);
	TEST_ASSERT_EQUAL_INT(0, f->destroyed);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	finish_container(container, f);
}

static void test_remove_from_another_context_fails(void)
{
	tmp_mkdir("other");
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

	struct ocre_container *container = create_container("c");

	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(other, container, NULL));
	assert_count(1);
	ASSERT_STATUS(CREATED, container);
}

static void test_destroy_with_container_that_stays_paused(void)
{
	tmp_mkdir("other");
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

	struct ocre_container *container = ocre_context_create_container(other, "image.wasm", "c", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));

	/* It must not wait forever for the container */

	fake.kill_result = -1;
	TEST_ASSERT_NOT_EQUAL(0, ocre_destroy_context(other));
	ASSERT_STATUS(PAUSED, container);

	/* The context is still valid */

	fake.kill_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
}

/* The files stay there until the container is removed, also if it is started again */
static void test_filesystem_lifetime(void)
{
	struct ocre_container *container = create_with_filesystem("c");
	TEST_ASSERT_NOT_NULL(container);

	tmp_mkdir("containers/c/rootfs/dir");
	tmp_write("containers/c/rootfs/dir/file", "x", 1);

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		finish_container(container, fake_last());
		TEST_ASSERT_TRUE(tmp_exists("containers/c/rootfs/dir/file"));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
	TEST_ASSERT_TRUE(tmp_exists("containers"));
}

/* The files of a container are removed, and this can take a long time */

static sem_t removes;
static sem_t removed;
static bool holds_remove;
static bool other_removes; /* Another process does it a moment before */

int __real_ocre_util_rm_rf(const char *path);

int __wrap_ocre_util_rm_rf(const char *path)
{
	if (__atomic_load_n(&holds_remove, __ATOMIC_SEQ_CST)) {
		sem_post(&removes);
		sem_wait(&removed);
	}

	if (other_removes) {
		__real_ocre_util_rm_rf(path);
	}

	return __real_ocre_util_rm_rf(path);
}

static int remove_worker(void *container)
{
	return ocre_context_remove_container(context, container, NULL);
}

static int destroy_worker(void *arg)
{
	return ocre_destroy_context(arg);
}

static void test_others_do_not_wait_for_the_files(void)
{
	static const char *const capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.capabilities = (const char **)capabilities};
	const struct ocre_container_args auto_args = {.capabilities = (const char **)capabilities, .auto_remove = true};
	struct worker worker, destroyer;

	TEST_ASSERT_EQUAL_INT(0, sem_init(&removes, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, sem_init(&removed, 0, 0));

	for (int i = 0; i < 2; i++) {
		struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "slow", false,
										 i ? &auto_args : &args, NULL);

		TEST_ASSERT_NOT_NULL(container);
		fake.exit_at_once = true;
		__atomic_store_n(&holds_remove, true, __ATOMIC_SEQ_CST);
		worker_start(&worker, i ? start_worker : remove_worker, container);
		sem_wait(&removes);

		/* It is gone for everybody else, and its name is free */

		__atomic_store_n(&holds_remove, false, __ATOMIC_SEQ_CST);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
		TEST_ASSERT_FALSE(tmp_exists("containers/slow"));
		TEST_ASSERT_TRUE(tmp_exists("containers/.removed-0"));

		struct ocre_container *other = create_with_args("slow", &args);

		TEST_ASSERT_NOT_NULL(other);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, other, NULL));

		if (i) {
			/* The thread of the container still needs the context */

			worker_start(&destroyer, destroy_worker, context);
			usleep(50000);
			TEST_ASSERT_FALSE(__atomic_load_n(&destroyer.finished, __ATOMIC_SEQ_CST));
		}

		sem_post(&removed);
		TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
		TEST_ASSERT_FALSE(tmp_exists("containers/.removed-0"));
	}

	TEST_ASSERT_EQUAL_INT(0, worker_join(&destroyer));
	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);
	sem_destroy(&removes);
	sem_destroy(&removed);
}

static void test_remove_if_the_files_are_gone(void)
{
	struct ocre_container *container = create_with_filesystem("c");
	TEST_ASSERT_NOT_NULL(container);

	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("containers/c/rootfs")));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("containers/c")));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	assert_count(0);
}

static int create_gone_worker(void *arg)
{
	return create_with_filesystem("gone") != NULL;
}

/* They cannot get another name, so nobody can create a container with the same name before they are removed */
static void test_same_name_if_the_files_are_gone(void)
{
	struct worker remover, creator;
	struct ocre_container *container = create_with_filesystem("gone");

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, sem_init(&removes, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, sem_init(&removed, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("containers/gone/rootfs")));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("containers/gone")));
	__atomic_store_n(&holds_remove, true, __ATOMIC_SEQ_CST);
	worker_start(&remover, remove_worker, container);
	sem_wait(&removes);
	__atomic_store_n(&holds_remove, false, __ATOMIC_SEQ_CST);
	worker_start(&creator, create_gone_worker, NULL);
	usleep(200000);
	sem_post(&removed);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&remover));
	TEST_ASSERT_EQUAL_INT(1, worker_join(&creator));
	TEST_ASSERT_TRUE(tmp_exists("containers/gone/rootfs"));
	sem_destroy(&removes);
	sem_destroy(&removed);
}

static void test_leftovers_that_another_process_removes(void)
{
	tmp_mkdir("containers/left");
	tmp_mkdir("containers/.removed-0");
	other_removes = true;

	const int rc = ocre_delete_container_workdirs(tmp_dir);

	other_removes = false;
	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_FALSE(tmp_exists("containers/left"));
	TEST_ASSERT_FALSE(tmp_exists("containers/.removed-0"));
}

/* Threads */

static int create_same_worker(void *arg)
{
	return create_with_filesystem("same") != NULL;
}

/* Each of them needs a stack, and so does its container */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define THREADS 3
#else
#define THREADS 8
#endif

static void test_concurrent_create_same_id(void)
{
	for (int round = 0; round < 20; round++) {
		struct worker workers[THREADS];
		int created = 0;

		for (int i = 0; i < THREADS; i++) {
			worker_start(&workers[i], create_same_worker, NULL);
		}

		for (int i = 0; i < THREADS; i++) {
			created += worker_join(&workers[i]);
		}

		TEST_ASSERT_EQUAL_INT(1, created);
		assert_count(1);
		TEST_ASSERT_TRUE(tmp_exists("containers/same"));
		TEST_ASSERT_EQUAL_INT(0,
				      ocre_context_remove_container(
					      context, ocre_context_get_container_by_id(context, "same", NULL), NULL));
	}
}

static int life_cycle_worker(void *arg)
{
	for (int i = 0; i < CONTAINER_ROUNDS(25 * THREADS) / THREADS; i++) {
		int exit_code = -1;

		struct ocre_container *container = create_with_filesystem(arg);
		if (!container || ocre_container_start(container, NULL) ||
		    ocre_container_wait(container, &exit_code, -1, NULL) || exit_code != 8 ||
		    ocre_context_get_container_by_id(context, arg, NULL) != container ||
		    ocre_context_remove_container(context, container, NULL)) {
			return -1;
		}
	}

	return 0;
}

static void test_concurrent_life_cycles(void)
{
	static const char *const ids[] = {"a", "b", "c", "d", "e", "f", "g", "h"};
	struct worker workers[THREADS];

	fake.exit_at_once = true;
	fake.exit_code = 8;

	for (int i = 0; i < THREADS; i++) {
		worker_start(&workers[i], life_cycle_worker, (void *)ids[i]);
	}

	for (int i = 0; i < THREADS; i++) {
		TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[i]));
	}

	assert_count(0);
}

/* Load and close */

static struct ocre_container *load(struct ocre_context *other, const char *id, char *image)
{
	const struct ocre_container_config config = {
		.image = image,
		.detached = true,
		.auto_remove = true,
		.capabilities = (char *[]){"filesystem", NULL},
	};

	return load_config(other, id, &config, true);
}

static void test_load_and_close(void)
{
	tmp_mkdir("other");
	tmp_mkdir("other/images");
	tmp_mkdir("other/containers");
	tmp_mkdir("other/containers/a");
	tmp_write("other/containers/a/file", "abc", 3);

	/* The second time, it also has a root filesystem */

	for (int i = 0; i < 2; i++) {
		struct ocre_context *other = ocre_context_create(tmp_path("other"), NULL, 0, false, NULL);
		TEST_ASSERT_NOT_NULL(other);

		struct ocre_container *container = load(other, "a", "image.wasm");
		TEST_ASSERT_NOT_NULL(container);
		ASSERT_STATUS(CREATED, container);
		TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(other, "a", NULL));
		TEST_ASSERT_TRUE(tmp_exists("other/containers/a/rootfs"));

		/* It is already loaded */

		TEST_ASSERT_NULL(load(other, "a", "image.wasm"));

		TEST_ASSERT_EQUAL_INT(0, ocre_context_close(other));
		TEST_ASSERT_TRUE(tmp_exists("other/containers/a/file"));
		TEST_ASSERT_TRUE(tmp_exists("other/containers/a/rootfs"));
	}
}

/* Each path can only be used once, also in a container that was saved */
static void test_load_repeated_mounts(void)
{
	tmp_mkdir("containers/a");

	struct ocre_container_config config = {
		.image = "image.wasm",
		.mounts = (char *[]){HOST_DIRECTORY ":/a", OTHER_HOST_DIRECTORY ":/b", "/usr:/a/", NULL},
	};

	TEST_ASSERT_NULL(load_config(context, "a", &config, false));
	TEST_ASSERT_NULL(load_config(context, "a", &config, true));

	config.mounts = (char *[]){HOST_DIRECTORY ":/a", NULL};
	config.devices = (char *[]){"/a=null", NULL};
	TEST_ASSERT_NULL(load_config(context, "a", &config, true));
}

/* The process of a container gets all its settings, but the supervisor does some of them */
static void test_load_settings_of_the_supervisor(void)
{
	tmp_mkdir("containers/a");

	const struct ocre_container_config config = {
		.image = "image.wasm",
		.detached = true,
		.auto_remove = true,
		.interactive = true,
		.restart = "always",
	};

	struct ocre_container *container = load_config(context, "a", &config, false);
	TEST_ASSERT_NOT_NULL(container);

	/* It does not start again by itself, and it is not removed */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	fake_exit(fake_last(), 1);
	ASSERT_EXIT_CODE(1, container);
	usleep(300000);
	ASSERT_STATUS(EXITED, container);
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);
	assert_count(1);
}

static void test_load_failure_keeps_files(void)
{
	tmp_mkdir("containers/a");
	tmp_write("containers/a/file", "abc", 3);

	TEST_ASSERT_NULL(load(context, NULL, "image.wasm"));
	TEST_ASSERT_NULL(load(context, "../a", "image.wasm"));
	TEST_ASSERT_NULL(load(context, "a", "../image.wasm"));

	const struct ocre_container_config config = {.image = "image.wasm", .runtime = "unknown"};
	TEST_ASSERT_NULL(load_config(context, "a", &config, true));

	assert_count(0);
	TEST_ASSERT_TRUE(tmp_exists("containers/a/file"));
}

static void test_remove_loaded_container(void)
{
	tmp_mkdir("containers/a");
	tmp_write("containers/a/file", "abc", 3);
	tmp_mkdir("containers/b");

	/* Also without the capability, which is when a container that is created does not have a directory */

	const struct ocre_container_config config = {.image = "image.wasm"};
	struct ocre_container *container = load_config(context, "a", &config, true);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	assert_count(0);
	TEST_ASSERT_FALSE(tmp_exists("containers/a"));
	TEST_ASSERT_TRUE(tmp_exists("containers/b"));
}

/* Create a container with the ocre:shared_heap capability, and return the memory that the runtime engine gets */
static void *create_with_shared_heap(struct ocre_context *in)
{
	const char *capabilities[] = {"ocre:shared_heap", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities};

	store_image(ocre_context_get_working_directory(in), "image.wasm", NULL);
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(in, "image.wasm", NULL, true, &args, NULL));

	return fake_last()->shared_heap;
}

static void test_shared_heap(void)
{
	create_container("none");
	TEST_ASSERT_NULL(fake_last()->shared_heap);
	TEST_ASSERT_EQUAL(0, fake_last()->shared_heap_size);

	unsigned char *shared_heap = create_with_shared_heap(context);

	TEST_ASSERT_NOT_NULL(shared_heap);
	TEST_ASSERT_GREATER_THAN(0, fake_last()->shared_heap_size);
	TEST_ASSERT_EACH_EQUAL_UINT8(0, shared_heap, fake_last()->shared_heap_size);

	/* The containers in the same context have the same memory, and it keeps the content */

	shared_heap[0] = 1;
	TEST_ASSERT_EQUAL_PTR(shared_heap, create_with_shared_heap(context));
	TEST_ASSERT_EQUAL_UINT8(1, shared_heap[0]);
}

static void test_shared_heap_of_each_context(void)
{
	tmp_mkdir("other");
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

	unsigned char *shared_heap = create_with_shared_heap(context);
	unsigned char *other_shared_heap = create_with_shared_heap(other);

	TEST_ASSERT_NOT_NULL(shared_heap);
	TEST_ASSERT_NOT_NULL(other_shared_heap);
	TEST_ASSERT_TRUE(shared_heap != other_shared_heap);

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
}

static void test_external_shared_heap(void)
{
	unsigned char memory[1] = {0};

	tmp_mkdir("other");
	tmp_mkdir("other/images");
	struct ocre_context *other = ocre_context_create(tmp_path("other"), memory, sizeof(memory), false, NULL);
	TEST_ASSERT_NOT_NULL(other);
	TEST_ASSERT_EQUAL_PTR(memory, create_with_shared_heap(other));
	TEST_ASSERT_EQUAL(sizeof(memory), fake_last()->shared_heap_size);

	/* This does not free it */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_close(other));
}

int main(void)
{
#ifndef __ZEPHYR__ /* Files have no permissions there */
	/* A test needs files that another user can read */

	umask(022);
#endif
	UNITY_BEGIN();
	RUN_TEST(test_create_defaults);
	RUN_TEST(test_input_of_detached_containers);
	RUN_TEST(test_create_with_everything);
	RUN_TEST(test_create_uses_the_runtime_by_name);
	RUN_TEST(test_create_rejects_invalid_names);
	RUN_TEST(test_create_rejects_invalid_mounts);
	RUN_TEST(test_create_rejects_unreadable_mounts);
	RUN_TEST(test_create_rejects_invalid_devices);
	RUN_TEST(test_paths_of_devices);
	RUN_TEST(test_source_of_devices);
	RUN_TEST(test_create_rejects_repeated_paths);
	RUN_TEST(test_devices_in_relative_directory);
	RUN_TEST(test_create_with_volumes);
	RUN_TEST(test_remove_volume);
	RUN_TEST(test_remove_image);
	RUN_TEST(test_create_with_bad_volume_directory);
	RUN_TEST(test_volume_in_directory_with_colon);
	RUN_TEST(test_volumes_of_failed_create);
	RUN_TEST(test_create_same_id_fails);
	RUN_TEST(test_create_same_id_keeps_files);
	RUN_TEST(test_create_random_id_ignores_old_directories);
	RUN_TEST(test_create_failure_in_the_runtime);
	RUN_TEST(test_create_without_memory);
	RUN_TEST(test_create_without_system_resources);
	RUN_TEST(test_context_without_memory);
	RUN_TEST(test_random_ids);
	RUN_TEST(test_random_id_already_in_use);
	RUN_TEST(test_random_id_failure);
	RUN_TEST(test_get_by_id);
	RUN_TEST(test_get_containers);
	RUN_TEST(test_get_containers_while_removed);
	RUN_TEST(test_get_containers_without_memory);
	RUN_TEST(test_null_arguments);
	RUN_TEST(test_remove_created_and_stopped);
	RUN_TEST(test_remove_exited);
	RUN_TEST(test_remove_running_or_paused_fails);
	RUN_TEST(test_remove_from_another_context_fails);
	RUN_TEST(test_destroy_with_container_that_stays_paused);
	RUN_TEST(test_filesystem_lifetime);
	RUN_TEST(test_others_do_not_wait_for_the_files);
	RUN_TEST(test_remove_if_the_files_are_gone);
	RUN_TEST(test_same_name_if_the_files_are_gone);
	RUN_TEST(test_leftovers_that_another_process_removes);
	RUN_TEST(test_concurrent_create_same_id);
	RUN_TEST(test_concurrent_life_cycles);
	RUN_TEST(test_load_and_close);
	RUN_TEST(test_load_repeated_mounts);
	RUN_TEST(test_load_settings_of_the_supervisor);
	RUN_TEST(test_load_failure_keeps_files);
	RUN_TEST(test_remove_loaded_container);
	RUN_TEST(test_shared_heap);
	RUN_TEST(test_shared_heap_of_each_context);
	RUN_TEST(test_external_shared_heap);
	return UNITY_END();
}
