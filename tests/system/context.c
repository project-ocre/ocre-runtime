/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

#include "apps/image.h"
#include "apps/sleep_wasm.h"
#include "list_containers.h"

struct ocre_context *context;

void setUp(void)
{
	context = NULL;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);

	/* A container that only exits when it is killed */

	write_image(context, "sleep.wasm", sleep_wasm, sizeof(sleep_wasm));
}

void tearDown(void)
{
	remove_image(context, "sleep.wasm");

	int rc = ocre_destroy_context(context);

#ifdef CONFIG_OCRE_KEEP_CONTAINERS
	/* The next test must not find them */

	struct ocre_container *container;

	context = ocre_create_context(NULL, NULL);
	while (context && list_containers(context, &container, 1) == 1 &&
	       !ocre_context_remove_container(context, container, NULL)) {
	}

	rc = rc || ocre_context_get_container_count(context) || ocre_destroy_context(context);
#endif

	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(0, rc);
}

#ifdef CONFIG_OCRE_KEEP_CONTAINERS
/* As after a reset */
static void reopen(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
}

static ocre_container_status_t get_status(const char *id)
{
	struct ocre_container *container = ocre_context_get_container_by_id(context, id, NULL);

	TEST_ASSERT_NOT_NULL_MESSAGE(container, id);

	return ocre_container_get_status(container);
}

void test_ocre_context_keep_containers(void)
{
	static const char *const ids[] = {"always", "unless-stopped", "no"};

	for (int i = 0; i < 3; i++) {
		const struct ocre_container_args args = {.restart = ids[i]};
		struct ocre_container *container =
			ocre_context_create_container(context, "sleep.wasm", ids[i], true, &args, NULL);

		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	}

	for (int i = 0; i < 3; i++) {
		reopen();
		TEST_ASSERT_EQUAL_INT(3, ocre_context_get_container_count(context));

		for (int j = 0; j < 3; j++) {
			TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_CONTAINER_STATUS_CREATED, get_status(ids[j]), ids[j]);
		}

		/* In the second round, the user has killed it. In the third one, this is still so. */

		TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
		TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_RUNNING, get_status("always"));
		TEST_ASSERT_EQUAL_INT(i ? OCRE_CONTAINER_STATUS_CREATED : OCRE_CONTAINER_STATUS_RUNNING,
				      get_status("unless-stopped"));
		TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, get_status("no"));

		if (!i) {
			struct ocre_container *container =
				ocre_context_get_container_by_id(context, "unless-stopped", NULL);

			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
		} else {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_stop_containers(context, 1000));
			TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_STOPPED, get_status("always"));
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(
					 context, ocre_context_get_container_by_id(context, "always", NULL), NULL));
	reopen();
	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));
}
#endif

void test_ocre_context_initialized(void)
{
	/* Context is initialized */

	TEST_ASSERT_NOT_NULL(context);
}

void test_ocre_context_get_working_directory_ok(void)
{
	/* Try to get working directory with good context */

	TEST_ASSERT_NOT_NULL(ocre_context_get_working_directory(context));
}

void test_ocre_context_get_working_directory_err(void)
{
	/* Try to get working directory with bad context */

	TEST_ASSERT_NULL(ocre_context_get_working_directory(NULL));
}

void test_ocre_context_create_container_null_context(void)
{
	/* Try to create container with bad context */

	TEST_ASSERT_NULL(ocre_context_create_container(NULL, "hello-world.wasm", NULL, false, NULL, NULL));
}

void test_ocre_context_create_container_bad_ids(void)
{
	/* Try to create container with bad ids */

	TEST_ASSERT_NULL(ocre_context_create_container(context, NULL, NULL, false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "", NULL, false,
						       &(const struct ocre_container_args){.runtime = ""}, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", ".", false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "..", false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "/", false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "/somewhere", false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "some/where", false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, ".", NULL, false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "..", NULL, false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "/", NULL, false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "/somewhere", NULL, false, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "some/where", NULL, false, NULL, NULL));
}

void test_ocre_context_create_container_bad_runtimes(void)
{
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false,
						       &(const struct ocre_container_args){.runtime = "does-not-exit"},
						       NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false,
						       &(const struct ocre_container_args){.runtime = ""}, NULL));
}

void test_ocre_context_create_container_bad_mounts(void)
{
	struct ocre_container_args bad_mounts = {0};

	bad_mounts.mounts = (const char *[]){"no-colon", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"./no_abs_path:/hello", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"/tmp:/", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"/tmp:no_abs", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"/tmp:", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"/tmp", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));

	bad_mounts.mounts = (const char *[]){"/tmp:/ok", "bad", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", NULL, false, &bad_mounts, NULL));
}

void test_ocre_context_remove_bad_container(void)
{
	/* Try to remove a non-existent container */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, NULL, NULL));
}

void test_ocre_context_remove_bad_context(void)
{
	/* Try to remove containers from null context */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(NULL, NULL, NULL));
}

void test_ocre_context_create_container_ok(void)
{
	/* Create a valid container, with the name of the built-in runtime engine */

	const struct ocre_container_args args = {.runtime = "wamr/wasip1"};
	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_container_null_runtime_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_container_with_id_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "test-container", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Check container id */

	TEST_ASSERT_EQUAL_STRING("test-container", ocre_container_get_id(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_start_container_filesystem(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				"filesystem",
				NULL,
			},
	};

	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "filesystem.wasm", NULL, false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* It only succeeds if it was able to use the filesystem */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_container_with_id_twice(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "test-container", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Another container with the same id should fail */

	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "hello-world.wasm", "test-container", false, NULL, NULL));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_container_and_forget(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "should-not-leak", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Do not remove the container. When the context is destroyed, the container will be removed automatically */
}

void test_ocre_context_create_wait_remove(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* Wait for the container to finish */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(0, status);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_ocre_api(void)
{
	/* It does not exist anymore */

	const struct ocre_container_args args = {.capabilities = (const char *[]){"filesystem", "ocre:api", NULL}};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "id", true, &args, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* Nothing is left, so the same name can be used again */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "id", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The runtime engine and the drivers find these problems, and on Linux another process can tell them. The user gets the
 * same texts everywhere. The structure is never initialized.
 */
static void assert_refused(enum ocre_error_code code, const char *text, const char *image,
			   const struct ocre_container_args *arguments)
{
	struct ocre_error error;

	memset(&error, 0xa5, sizeof(error));
	TEST_ASSERT_NULL_MESSAGE(ocre_context_create_container(context, image, "id", true, arguments, &error), text);
	TEST_ASSERT_EQUAL_STRING(text, error.text);
	TEST_ASSERT_EQUAL_INT_MESSAGE(code, error.code, text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_ocre_context_errors(void)
{
	static const uint8_t text_file[] = "This is not a program";
	struct ocre_container *container;
	struct ocre_error error;

	assert_refused(OCRE_ERROR_NOT_FOUND, "Image 'missing.wasm' does not exist", "missing.wasm", NULL);
	assert_refused(OCRE_ERROR_FAILED, "There is no runtime engine 'other'", "return0.wasm",
		       &(const struct ocre_container_args){.runtime = "other"});
	assert_refused(
		OCRE_ERROR_FAILED,
		"The capability 'ocre:api' does not exist anymore. Use virtual files instead, with the option '-D'",
		"return0.wasm",
		&(const struct ocre_container_args){.capabilities = (const char *[]){"ocre:api", NULL}});

	write_image(context, "text.wasm", text_file, sizeof(text_file));
	memset(&error, 0xa5, sizeof(error));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "text.wasm", "id", true, NULL, &error));
	remove_image(context, "text.wasm");
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, error.code);
	TEST_ASSERT_EQUAL_STRING_LEN("The image 'text.wasm' cannot be used: ", error.text, 38);
	ocre_error_clear(&error);

	memset(&error, 0xa5, sizeof(error));
	container = ocre_context_create_container(context, "return0.wasm", "id", true, NULL, &error);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
	TEST_ASSERT_NULL(error.text);

	TEST_ASSERT_NULL(ocre_context_create_container(context, "return0.wasm", "id", true, NULL, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_EXISTS, error.code);
	TEST_ASSERT_EQUAL_STRING("Container with ID 'id' already exists", error.text);
	ocre_error_clear(&error);

	TEST_ASSERT_LESS_THAN_INT(0, ocre_container_kill(container, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, error.code);
	TEST_ASSERT_EQUAL_STRING("Container 'id' is not running", error.text);
	ocre_error_clear(&error);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
	TEST_ASSERT_NULL(error.text);

	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "id", &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
	TEST_ASSERT_EQUAL_STRING("Container 'id' does not exist", error.text);
	ocre_error_clear(&error);
}

void test_ocre_context_kill_stopped(void)
{
	struct ocre_container *container =
		ocre_context_create_container(context, "return1.wasm", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* It ends by itself, so it cannot be killed anymore */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_kill(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_create_kill_wait_remove(void)
{
	/* Create a valid container */

	struct ocre_container *container = ocre_context_create_container(context, "sleep.wasm", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* Check container status */
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* Kill the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	/* Wait for the container to finish */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	/* Check return status */

	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_context_get_container_count_null(void)
{
	/* Without a context, there is no number */

	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_container_count(NULL));
}

void test_ocre_context_get_container_count(void)
{
	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* Create a valid container */

	struct ocre_container *container1 =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container1);

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Create another valid container */

	struct ocre_container *container2 =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container2);

	/* There must be two containers */

	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container1, NULL));

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container2, NULL));

	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_ocre_context_get_container_by_id_error(void)
{
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "bad_id", NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, NULL, NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(NULL, "bad_id", NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(NULL, NULL, NULL));
}

void test_ocre_context_get_container_by_id_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "my-id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Get container by ID */

	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "my-id", NULL));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

static void count_container(void *arg, const struct ocre_container_info *info)
{
	int *count = arg;

	(void)info;

	(*count)++;
}

void test_ocre_context_get_containers_err(void)
{
	int count = 0;

	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(context, NULL, NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, NULL, NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, NULL, count_container, &count, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(context, "bad_id", count_container, &count, NULL));
	TEST_ASSERT_EQUAL_INT(0, count);
}

void test_ocre_context_get_containers_zero(void)
{
	int count = 0;

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, NULL, count_container, &count, NULL));
	TEST_ASSERT_EQUAL_INT(0, count);
}

void test_ocre_context_get_containers_ok(void)
{
	struct ocre_container *containers[3];

	/* Create a valid container */

	struct ocre_container *container1 =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container1);

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, list_containers(context, containers, 3));
	TEST_ASSERT_EQUAL_PTR(container1, containers[0]);

	/* Create another valid container */

	struct ocre_container *container2 =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container2);

	/* There must be two containers, and the oldest one is first */

	TEST_ASSERT_EQUAL_INT(2, list_containers(context, containers, 3));
	TEST_ASSERT_EQUAL_PTR(container1, containers[0]);
	TEST_ASSERT_EQUAL_PTR(container2, containers[1]);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container1, NULL));

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, list_containers(context, containers, 3));
	TEST_ASSERT_EQUAL_PTR(container2, containers[0]);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container2, NULL));

	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, list_containers(context, containers, 3));
}

struct expected_container {
	struct ocre_container_info info;
	int count;
};

static void check_container(void *arg, const struct ocre_container_info *info)
{
	struct expected_container *expected = arg;

	expected->count++;

	TEST_ASSERT_EQUAL_STRING(expected->info.id, info->id);
	TEST_ASSERT_EQUAL_STRING(expected->info.image, info->image);
	TEST_ASSERT_EQUAL(expected->info.status, info->status);
	TEST_ASSERT_EQUAL(expected->info.detached, info->detached);
}

void test_ocre_context_get_containers_info(void)
{
	struct expected_container a = {{"a", "hello-world.wasm", OCRE_CONTAINER_STATUS_CREATED, false}, 0};
	struct expected_container b = {{"b", "sleep.wasm", OCRE_CONTAINER_STATUS_CREATED, true}, 0};

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, a.info.image, "a", false, NULL, NULL));

	struct ocre_container *container = ocre_context_create_container(context, b.info.image, "b", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* Only the one that we ask for */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, "a", check_container, &a, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, "b", check_container, &b, NULL));

	/* The status is the one of this moment */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	b.info.status = OCRE_CONTAINER_STATUS_RUNNING;
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, "b", check_container, &b, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	b.info.status = OCRE_CONTAINER_STATUS_STOPPED;
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, "b", check_container, &b, NULL));

	TEST_ASSERT_EQUAL_INT(1, a.count);
	TEST_ASSERT_EQUAL_INT(3, b.count);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(context, "b", check_container, &b, NULL));
	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "a", NULL), NULL));
}

void test_ocre_context_create_container_detached_mode(void)
{
	/* Create a valid detached container*/

	struct ocre_container *detached_container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(detached_container);

	/* Create a valid non-detached container*/

	struct ocre_container *non_detached_container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(non_detached_container);

	/* Check detached status */

	TEST_ASSERT_TRUE(ocre_container_is_detached(detached_container));

	/* Check non-detached status */

	TEST_ASSERT_FALSE(ocre_container_is_detached(non_detached_container));

	/* Check detached status from NULL should be false */

	TEST_ASSERT_FALSE(ocre_container_is_detached(NULL));

	/* It is the same while the container runs */

	struct ocre_container *running = ocre_context_create_container(context, "sleep.wasm", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(running);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(running, NULL));
	TEST_ASSERT_TRUE(ocre_container_is_detached(running));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(running, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(running, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, running, NULL));

	/* Remove the containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, detached_container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, non_detached_container, NULL));
}

void test_ocre_context_auto_remove(void)
{
	/* More than once, because the ID must be available again */

	for (int i = 0; i < 3; i++) {
		struct ocre_container *container =
			ocre_context_create_container(context, "hello-world.wasm", "auto", false,
						      &(const struct ocre_container_args){.auto_remove = true}, NULL);
		TEST_ASSERT_NOT_NULL(container);

		/* It is there until it is started */

		TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
		TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		/* The pointer is not valid anymore */

		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
		TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "auto", NULL));
	}
}

void test_ocre_context_auto_remove_not_started(void)
{
	/* It can also be removed as usual */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "auto", false,
					      &(const struct ocre_container_args){.auto_remove = true}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_ocre_context_auto_remove_detached(void)
{
	struct ocre_container *container = ocre_context_create_container(
		context, "sleep.wasm", "auto", true, &(const struct ocre_container_args){.auto_remove = true}, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	for (int i = 0; i < 200 && ocre_context_get_container_count(context); i++) {
		usleep(20000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(container));
	ocre_container_release(container);
}

/* That the runtime engine runs the same instance again is in input_output.c, which can count the runs */
void test_ocre_context_restart_policy_refused(void)
{
	static const struct {
		const char *restart;
		bool detached;
		bool auto_remove;
	} refused[] = {
		{"always", false, false},
		{"on-failure", true, true},
		{"sometimes", true, false},
	};

	for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
		const struct ocre_container_args args = {
			.restart = refused[i].restart,
			.auto_remove = refused[i].auto_remove,
		};

		TEST_ASSERT_NULL_MESSAGE(ocre_context_create_container(context, "return1.wasm", "restart",
								       refused[i].detached, &args, NULL),
					 refused[i].restart);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* As several shells do. They all use the same few containers, and look for them each time. */

#define STRESS_THREADS 3
#define STRESS_ROUNDS  20

static void end_and_remove(const char *id, unsigned int random)
{
	struct ocre_container *container = ocre_context_get_container_by_id(context, id, NULL);

	if (!container || ocre_context_hold_container(context, container)) {
		return;
	}

	if (random & 8) {
		ocre_container_start(container, NULL);
	}

	if (random & 16) {
		ocre_container_stop(container, NULL);
	}

	ocre_container_kill(container, NULL);
	ocre_container_wait(container, NULL, -1, NULL);
	ocre_context_remove_container(context, container, NULL);
	ocre_container_release(container);
}

static void *stress_thread(void *arg)
{
	unsigned int number = *(const unsigned int *)arg;

	for (int i = 0; i < STRESS_ROUNDS; i++) {
		struct ocre_container *list[4];

		/* A simple generator of random numbers, because not all the systems have rand_r() */

		number = number * 1103515245 + 12345;

		const unsigned int random = number >> 16;
		const char id[] = {'a' + random % 2, '\0'};
		const bool auto_remove = random & 2;
		const bool sleeps = random & 4;
		const struct ocre_container_args args = {
			.restart = auto_remove ? NULL : "always",
			.auto_remove = auto_remove,
		};

		struct ocre_container *container = ocre_context_create_container(
			context, sleeps ? "sleep5_return0.wasm" : "return1.wasm", id, true, &args, NULL);
		if (container && !ocre_context_hold_container(context, container)) {
			ocre_container_start(container, NULL);
			ocre_container_release(container);
		}

		int count = list_containers(context, list, 4);

		for (int j = 0; j < count; j++) {
			if (!ocre_context_hold_container(context, list[j])) {
				if (strlen(ocre_container_get_id(list[j])) != 1) {
					return NULL;
				}

				ocre_container_get_status(list[j]);
				ocre_container_release(list[j]);
			}
		}

		end_and_remove(id, random);
	}

	return arg;
}

void test_ocre_context_stress(void)
{
	void *results[STRESS_THREADS];
	pthread_t threads[STRESS_THREADS];
	unsigned int numbers[STRESS_THREADS];

	for (int i = 0; i < STRESS_THREADS; i++) {
		numbers[i] = i;
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&threads[i], NULL, stress_thread, &numbers[i]));
	}

	for (int i = 0; i < STRESS_THREADS; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_join(threads[i], &results[i]));
		TEST_ASSERT_NOT_NULL(results[i]);
	}

	/* If somebody else started a container in the meantime, it is still there */

	for (int i = 0; i < 100 && ocre_context_get_container_count(context); i++) {
		end_and_remove("a", 0);
		end_and_remove("b", 0);
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

static void wait_until_running(struct ocre_container *container)
{
	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
		usleep(10000);
	}
}

static void *wait_thread(void *arg)
{
	struct ocre_container *container = arg;

	wait_until_running(container);

	return ocre_container_wait(container, NULL, -1, NULL) ? NULL : container;
}

static void *kill_thread(void *arg)
{
	struct ocre_container *container = arg;

	/* The other thread must be waiting before the container is removed. It also begins when the container runs,
	 * which can take a long time.
	 */

	wait_until_running(container);
	usleep(500000);

	return ocre_container_kill(container, NULL) ? NULL : container;
}

void test_ocre_context_auto_remove_while_waiting(void)
{
	void *waited;
	void *killed;
	pthread_t waiter;
	pthread_t killer;
	struct ocre_container *container = ocre_context_create_container(
		context, "sleep.wasm", "auto", false, &(const struct ocre_container_args){.auto_remove = true}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&waiter, NULL, wait_thread, container));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&killer, NULL, kill_thread, container));

	/* Everybody waits for the container, but only this thread removes it */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(waiter, &waited));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(killer, &killed));

	TEST_ASSERT_NOT_NULL(waited);
	TEST_ASSERT_NOT_NULL(killed);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_context_initialized);
	RUN_TEST(test_ocre_context_get_working_directory_ok);
	RUN_TEST(test_ocre_context_get_working_directory_err);
	RUN_TEST(test_ocre_context_create_container_null_context);
	RUN_TEST(test_ocre_context_create_container_bad_ids);
	RUN_TEST(test_ocre_context_create_container_bad_runtimes);
	RUN_TEST(test_ocre_context_create_container_bad_mounts);
	RUN_TEST(test_ocre_context_remove_bad_container);
	RUN_TEST(test_ocre_context_remove_bad_context);
	RUN_TEST(test_ocre_context_create_container_ok);
	RUN_TEST(test_ocre_context_create_container_null_runtime_ok);
	RUN_TEST(test_ocre_context_create_container_with_id_ok);
	RUN_TEST(test_ocre_context_create_container_detached_mode);
	RUN_TEST(test_ocre_context_create_container_with_id_twice);
	RUN_TEST(test_ocre_context_create_container_and_forget);
	RUN_TEST(test_ocre_context_create_wait_remove);
	RUN_TEST(test_ocre_context_create_ocre_api);
	RUN_TEST(test_ocre_context_errors);
	RUN_TEST(test_ocre_context_kill_stopped);
	RUN_TEST(test_ocre_context_create_kill_wait_remove);
	RUN_TEST(test_ocre_context_create_start_container_filesystem);
	RUN_TEST(test_ocre_context_get_container_count);
	RUN_TEST(test_ocre_context_get_container_count_null);
	RUN_TEST(test_ocre_context_get_container_by_id_error);
	RUN_TEST(test_ocre_context_get_container_by_id_ok);
	RUN_TEST(test_ocre_context_get_containers_err);
	RUN_TEST(test_ocre_context_get_containers_zero);
	RUN_TEST(test_ocre_context_get_containers_ok);
	RUN_TEST(test_ocre_context_get_containers_info);
	RUN_TEST(test_ocre_context_auto_remove);
	RUN_TEST(test_ocre_context_auto_remove_not_started);
	RUN_TEST(test_ocre_context_auto_remove_detached);
	RUN_TEST(test_ocre_context_auto_remove_while_waiting);
	RUN_TEST(test_ocre_context_restart_policy_refused);
	RUN_TEST(test_ocre_context_stress);
#ifdef CONFIG_OCRE_KEEP_CONTAINERS
	RUN_TEST(test_ocre_context_keep_containers);
#endif
	return UNITY_END();
}
