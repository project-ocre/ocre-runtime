/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <fcntl.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

struct ocre_context *context;
struct ocre_container *hello_world;
struct ocre_container *blinky;

void setUp(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				"ocre:api",
				NULL,
			},
	};

	ocre_initialize(NULL);
	context = ocre_create_context(NULL);

	hello_world = ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "hello", false, NULL,
						    STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	blinky = ocre_context_create_container(context, "blinky.wasm", "wamr/wasip1", NULL, true, &args, STDIN_FILENO,
					       STDOUT_FILENO, STDERR_FILENO);
}

void tearDown(void)
{
	ocre_container_kill(hello_world);
	ocre_container_kill(blinky);
	ocre_container_wait(hello_world, NULL);
	ocre_container_wait(blinky, NULL);
	ocre_context_remove_container(context, hello_world);
	ocre_context_remove_container(context, blinky);
	ocre_destroy_context(context);
	ocre_deinitialize();
}

void test_ocre_container_status_null(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(NULL));
}

void test_ocre_container_status(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(blinky));

	/* Start blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Kill blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, NULL));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(blinky));
}

void test_ocre_container_restart(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(hello_world));

	/* Run hello_world */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(hello_world));

	/* Run again */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(hello_world));
}

void test_ocre_container_kill(void)
{
	/* Run blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Kill blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));

	/* Wait for blinky to stop */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, &status));

	/* Return code should indicate killed */
	// TODO: FIX!!!
	TEST_ASSERT_EQUAL(0, status);

	/* Get status */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(blinky));
}

void test_ocre_container_destroy(void)
{
	/* Start blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));
}

void test_ocre_container_get_image_null(void)
{
	TEST_ASSERT_NULL(ocre_container_get_image(NULL));
}

void test_ocre_container_get_image_blinky(void)
{
	TEST_ASSERT_EQUAL_STRING("blinky.wasm", ocre_container_get_image(blinky));
}

void test_ocre_container_get_id_null(void)
{
	TEST_ASSERT_NULL(ocre_container_get_id(NULL));
}

void test_ocre_container_get_id_hello(void)
{
	TEST_ASSERT_EQUAL_STRING("hello", ocre_container_get_id(hello_world));
}

void test_ocre_container_pause_unpause_null(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_pause(NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_unpause(NULL));
}

void test_ocre_container_pause_unpause_wamr(void)
{
	/* Run blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Pause blinky. Does not work, will return -1 */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_pause(blinky));

	/* Should be running because pause does not work */
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Unpause blinky. Does not work, will return -1 */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_unpause(blinky));

	/* Should be running */
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Kill blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));

	/* Wait for blinky to stop */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, &status));
}

void test_ocre_container_stop_null(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop(NULL));
}

void test_ocre_container_stop_wamr(void)
{
	/* Run blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Stop blinky. Does not work, will return -1 */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop(blinky));

	/* Should be running because stop does not work */
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* Kill blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));

	/* Wait for blinky to stop */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, &status));
}

static struct ocre_container *create_from_bytes(const char *image, const uint8_t *data, size_t size,
						const struct ocre_container_args *args)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/images/%s", ocre_context_get_working_directory(context), image);

	/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL(size, write(fd, data, size));
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	struct ocre_container *container =
		ocre_context_create_container(context, image, NULL, NULL, true, args, -1, -1, -1);

	/* It is already loaded */

	unlink(path);

	TEST_ASSERT_NOT_NULL(container);

	return container;
}

void test_ocre_container_main_without_start(void)
{
	/* (module (memory (export "memory") 1) (func (export "main") (result i32) i32.const 42)) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60, 0x00, 0x01, 0x7f, 0x03, 0x02,
		0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x02, 0x06, 'm',	'e',  'm',  'o',  'r',	'y',
		0x02, 0x00, 0x04, 'm',	'a',  'i',  'n',  0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x2a, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("main.wasm", module, sizeof(module), NULL);

	for (int i = 0; i < 2; i++) {
		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_EQUAL_INT(42, status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_filesystem_twice(void)
{
	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", "filesystem", NULL},
	};

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, NULL, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_container_status_null);
	RUN_TEST(test_ocre_container_status);
	RUN_TEST(test_ocre_container_restart);
	RUN_TEST(test_ocre_container_kill);
	RUN_TEST(test_ocre_container_destroy);
	RUN_TEST(test_ocre_container_get_image_null);
	RUN_TEST(test_ocre_container_get_image_blinky);
	RUN_TEST(test_ocre_container_get_id_null);
	RUN_TEST(test_ocre_container_get_id_hello);
	RUN_TEST(test_ocre_container_pause_unpause_null);
	RUN_TEST(test_ocre_container_pause_unpause_wamr);
	RUN_TEST(test_ocre_container_stop_null);
	RUN_TEST(test_ocre_container_stop_wamr);
	RUN_TEST(test_ocre_container_main_without_start);
	RUN_TEST(test_ocre_container_filesystem_twice);
	return UNITY_END();
}
