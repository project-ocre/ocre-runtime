/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

/* A container that only exits when it is killed. Without ocre:api, there is only one that takes longer than the tests.
 */
#ifdef OCRE_TEST_NO_OCRE_API
#define LONG_RUNNING_IMAGE  "sleep5_return0.wasm"
#define OCRE_API_CAPABILITY NULL
#else
#define LONG_RUNNING_IMAGE  "blinky.wasm"
#define OCRE_API_CAPABILITY "ocre:api"
#endif

struct ocre_context *context;

void setUp(void)
{
	context = NULL;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(context);
}

void tearDown(void)
{
	int rc = ocre_destroy_context(context);

#ifdef CONFIG_OCRE_KEEP_CONTAINERS
	/* The next test must not find them */

	struct ocre_container *container;

	context = ocre_create_context(NULL);
	while (context && ocre_context_get_containers(context, &container, 1) == 1 &&
	       !ocre_context_remove_container(context, container)) {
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
	context = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(context);
}

static ocre_container_status_t get_status(const char *id)
{
	struct ocre_container *container = ocre_context_get_container_by_id(context, id);

	TEST_ASSERT_NOT_NULL_MESSAGE(container, id);

	return ocre_container_get_status(container);
}

void test_ocre_context_keep_containers(void)
{
	static const char *const ids[] = {"always", "unless-stopped", "no"};

	for (int i = 0; i < 3; i++) {
		/* Only one container at a time can use the timer of blinky.wasm */

		const struct ocre_container_args args = {.restart = ids[i]};
		struct ocre_container *container = ocre_context_create_container(
			context, "sleep5_return0.wasm", NULL, ids[i], true, false, &args, -1, -1, -1);

		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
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
			struct ocre_container *container = ocre_context_get_container_by_id(context, "unless-stopped");

			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
		} else {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_stop_containers(context, 1000));
			TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_STOPPED, get_status("always"));
		}
	}

	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "always")));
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

	TEST_ASSERT_NULL(ocre_context_create_container(NULL, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
}

void test_ocre_context_create_container_bad_ids(void)
{
	/* Try to create container with bad ids */

	TEST_ASSERT_NULL(ocre_context_create_container(context, NULL, NULL, NULL, false, false, NULL, STDIN_FILENO,
						       STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "", "", NULL, false, false, NULL, STDIN_FILENO,
						       STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", ".", false, false,
						       NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "..", false, false,
						       NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "/", false, false,
						       NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "/somewhere", false,
						       false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "some/where", false,
						       false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, ".", "wamr/wasip1", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "..", "wamr/wasip1", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "/", "wamr/wasip1", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "/somewhere", "wamr/wasip1", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "some/where", "wamr/wasip1", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
}

void test_ocre_context_create_container_bad_runtimes(void)
{
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "does-not-exit", NULL, false, false,
						       NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "", NULL, false, false, NULL,
						       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
}

void test_ocre_context_create_container_bad_mounts(void)
{
	struct ocre_container_args bad_mounts = {0};

	bad_mounts.mounts = (const char *[]){"no-colon", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"./no_abs_path:/hello", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"/tmp:/", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"/tmp:no_abs", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"/tmp:", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"/tmp", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	bad_mounts.mounts = (const char *[]){"/tmp:/ok", "bad", NULL};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false,
						       &bad_mounts, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));
}

void test_ocre_context_remove_bad_container(void)
{
	/* Try to remove a non-existent container */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, NULL));
}

void test_ocre_context_remove_bad_context(void)
{
	/* Try to remove containers from null context */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(NULL, NULL));
}

void test_ocre_context_create_container_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_container_null_runtime_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, NULL, false, false, NULL, STDIN_FILENO,
					      STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_container_with_id_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "test-container", false,
					      false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Check container id */

	TEST_ASSERT_EQUAL_STRING("test-container", ocre_container_get_id(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_start_container_filesystem(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				"filesystem",
				OCRE_API_CAPABILITY,
				NULL,
			},
	};

	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "filesystem.wasm", "wamr/wasip1", NULL, false, false, &args,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* It only succeeds if it was able to use the filesystem */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_container_with_id_twice(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "test-container", false,
					      false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Another container with the same id should fail */

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "test-container",
						       false, false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_container_and_forget(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "should-not-leak", false,
					      false, NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Do not remove the container. When the context is destroyed, the container will be removed automatically */
}

void test_ocre_context_create_wait_remove(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* Wait for the container to finish */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(0, status);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_no_ocre_api(void)
{
	/* Create a valid container but it won't work as we don't have ocre:api */

	struct ocre_container *container =
		ocre_context_create_container(context, "blinky.wasm", "wamr/wasip1", NULL, true, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* Wait for the container to finish */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));

	/* Check container status */
	// TODO: Maybe this should be error?

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

#ifdef OCRE_TEST_OCRE_API_NOT_BUILT
	/* Check return status. The functions do not exist, so it is aborted when it calls the first one. */

	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_ABORT, OCRE_WTERMSIG(status));
#else
	/* Check return status. It ends by itself, because its main() returns -1. */

	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(255, OCRE_WEXITSTATUS(status));
#endif

	/* Cannot kill stopped container */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_kill(container));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_create_kill_wait_remove(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				OCRE_API_CAPABILITY,
				NULL,
			},
	};

	/* Create a valid container and have ocre:api*/

	struct ocre_container *container =
		ocre_context_create_container(context, LONG_RUNNING_IMAGE, "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* Check container status */
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* Kill the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));

	/* Wait for the container to finish */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));

	/* Check container status */

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	/* Check return status */

	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_get_container_count_null(void)
{
	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_container_count(NULL));
}

void test_ocre_context_get_container_count(void)
{
	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* Create a valid container */

	struct ocre_container *container1 =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container1);

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Create another valid container */

	struct ocre_container *container2 =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container2);

	/* There must be two containers */

	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container1));

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container2));

	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_ocre_context_get_container_by_id_error(void)
{
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "bad_id"));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(NULL, "bad_id"));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(NULL, NULL));
}

void test_ocre_context_get_container_by_id_ok(void)
{
	/* Create a valid container */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "my-id", false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* Get container by ID */

	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "my-id"));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_context_get_containers_err(void)
{
	struct ocre_container *containers[1];
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(context, NULL, 0));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(context, NULL, 1));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, NULL, 0));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, NULL, 1));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, containers, 0));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_get_containers(NULL, containers, 1));
}

void test_ocre_context_get_containers_zero(void)
{
	struct ocre_container *containers[1];
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, containers, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, containers, 1));
}

void test_ocre_context_get_containers_ok(void)
{
	struct ocre_container *containers[2];

	/* Create a valid container */

	struct ocre_container *container1 =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container1);

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_containers(context, containers, 2));
	TEST_ASSERT_EQUAL_PTR(container1, containers[0]);

	/* Create another valid container */

	struct ocre_container *container2 =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container2);

	/* There must be two containers */

	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_containers(context, containers, 2));
	TEST_ASSERT_TRUE((containers[0] == container1 && containers[1] == container2) ||
			 (containers[0] == container2 && containers[1] == container1));

	/* We request only one. It must not write more than that. */

	containers[1] = NULL;
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_containers(context, containers, 1));
	TEST_ASSERT_TRUE(containers[0] == container1 || containers[0] == container2);
	TEST_ASSERT_NULL(containers[1]);

	/* We request zero */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, containers, 0));

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container1));

	/* There must be one container */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_containers(context, containers, 2));
	TEST_ASSERT_EQUAL_PTR(container2, containers[0]);

	/* Remove the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container2));

	/* There must be zero containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_containers(context, containers, 2));
}

void test_ocre_context_create_container_detached_mode(void)
{
	/* Create a valid detached container*/

	struct ocre_container *detached_container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, true, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(detached_container);

	/* Create a valid non-detached container*/

	struct ocre_container *non_detached_container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", NULL, false, false, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(non_detached_container);

	/* Check detached status */

	TEST_ASSERT_TRUE(ocre_container_is_detached(detached_container));

	/* Check non-detached status */

	TEST_ASSERT_FALSE(ocre_container_is_detached(non_detached_container));

	/* Check detached status from NULL should be false */

	TEST_ASSERT_FALSE(ocre_container_is_detached(NULL));

	/* Remove the containers */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, detached_container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, non_detached_container));
}

void test_ocre_context_auto_remove(void)
{
	/* More than once, because the ID must be available again */

	for (int i = 0; i < 3; i++) {
		struct ocre_container *container =
			ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "auto", false, true,
						      NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
		TEST_ASSERT_NOT_NULL(container);

		/* It is there until it is started */

		TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
		TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

		/* The pointer is not valid anymore */

		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
		TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "auto"));
	}
}

void test_ocre_context_auto_remove_not_started(void)
{
	/* It can also be removed as usual */

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "auto", false, true, NULL,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_ocre_context_auto_remove_detached(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				OCRE_API_CAPABILITY,
				NULL,
			},
	};

	struct ocre_container *container =
		ocre_context_create_container(context, LONG_RUNNING_IMAGE, "wamr/wasip1", "auto", true, true, &args,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));

	for (int i = 0; i < 200 && ocre_context_get_container_count(context); i++) {
		usleep(20000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(container));
	ocre_container_release(container);
}

/* The policies are tested with the command line. This is about the runtime engine: it runs the same instance again. */
void test_ocre_context_restart(void)
{
	int status;
	const struct ocre_container_args args = {.restart = "on-failure:2"};
	struct ocre_container *container =
		ocre_context_create_container(context, "return1.wasm", NULL, "restart", true, false, &args,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* After 100 and 200 ms. A slow device needs more time. Zephyr cannot do this in one call. */

	for (int i = 0; i < 15; i++) {
		usleep(100000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

/* As several shells do. They all use the same few containers, and look for them each time. */

#define STRESS_THREADS 3
#define STRESS_ROUNDS  20

static void end_and_remove(const char *id, unsigned int random)
{
	struct ocre_container *container = ocre_context_get_container_by_id(context, id);

	if (!container || ocre_context_hold_container(context, container)) {
		return;
	}

	if (random & 8) {
		ocre_container_start(container);
	}

	if (random & 16) {
		ocre_container_stop(container);
	}

	ocre_container_kill(container);
	ocre_container_wait(container, NULL);
	ocre_context_remove_container(context, container);
	ocre_container_release(container);
}

static void *stress_thread(void *arg)
{
	unsigned int number = *(const unsigned int *)arg;
	const struct ocre_container_args always = {.restart = "always"};

	for (int i = 0; i < STRESS_ROUNDS; i++) {
		struct ocre_container *list[4];

		/* A simple generator of random numbers, because not all the systems have rand_r() */

		number = number * 1103515245 + 12345;

		const unsigned int random = number >> 16;
		const char id[] = {'a' + random % 2, '\0'};
		const bool auto_remove = random & 2;
		const bool sleeps = random & 4;

		struct ocre_container *container = ocre_context_create_container(
			context, sleeps ? "sleep5_return0.wasm" : "return1.wasm", NULL, id, true, auto_remove,
			auto_remove ? NULL : &always, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
		if (container && !ocre_context_hold_container(context, container)) {
			ocre_container_start(container);
			ocre_container_release(container);
		}

		int count = ocre_context_get_containers(context, list, 4);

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

static void *wait_thread(void *arg)
{
	struct ocre_container *container = arg;

	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
		usleep(10000);
	}

	return ocre_container_wait(container, NULL) ? NULL : container;
}

static void *kill_thread(void *arg)
{
	struct ocre_container *container = arg;

	/* The other thread must be waiting before the container is removed */

	usleep(500000);

	/* This only fails if the container is not running yet, so it was not removed */

	while (ocre_container_kill(container)) {
		usleep(10000);
	}

	return container;
}

void test_ocre_context_auto_remove_while_waiting(void)
{
	void *waited;
	void *killed;
	pthread_t waiter;
	pthread_t killer;
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				OCRE_API_CAPABILITY,
				NULL,
			},
	};

	struct ocre_container *container =
		ocre_context_create_container(context, LONG_RUNNING_IMAGE, "wamr/wasip1", "auto", false, true, &args,
					      STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&waiter, NULL, wait_thread, container));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&killer, NULL, kill_thread, container));

	/* Everybody waits for the container, but only this thread removes it */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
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
	RUN_TEST(test_ocre_context_create_no_ocre_api);
	RUN_TEST(test_ocre_context_create_kill_wait_remove);
	RUN_TEST(test_ocre_context_create_start_container_filesystem);
	RUN_TEST(test_ocre_context_get_container_count);
	RUN_TEST(test_ocre_context_get_container_count_null);
	RUN_TEST(test_ocre_context_get_container_by_id_error);
	RUN_TEST(test_ocre_context_get_container_by_id_ok);
	RUN_TEST(test_ocre_context_get_containers_err);
	RUN_TEST(test_ocre_context_get_containers_zero);
	RUN_TEST(test_ocre_context_get_containers_ok);
	RUN_TEST(test_ocre_context_auto_remove);
	RUN_TEST(test_ocre_context_auto_remove_not_started);
	RUN_TEST(test_ocre_context_auto_remove_detached);
	RUN_TEST(test_ocre_context_auto_remove_while_waiting);
	RUN_TEST(test_ocre_context_restart);
	RUN_TEST(test_ocre_context_stress);
#ifdef CONFIG_OCRE_KEEP_CONTAINERS
	RUN_TEST(test_ocre_context_keep_containers);
#endif
	return UNITY_END();
}
