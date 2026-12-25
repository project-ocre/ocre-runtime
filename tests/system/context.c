/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdio.h>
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
	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(0, rc);
}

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

#ifdef OCRE_TEST_CONTAINER_HANDLES
	/* The container is somewhere else, so the pointer is always valid */

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));

	for (int i = 0; i < 200 && ocre_context_get_container_count(context); i++) {
		usleep(20000);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(container));
#else
	TEST_ASSERT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
#endif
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
	return UNITY_END();
}
