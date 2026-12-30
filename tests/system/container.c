/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <signal.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

#include "apps/files_wasm.h"
#include "apps/image.h"
#include "apps/shared_heap_wasm.h"
#include "apps/sleep_wasm.h"
#include "apps/threads_wasm.h"

#include "apps/sockets_wasm.h"

struct ocre_context *context;
struct ocre_container *hello_world;
struct ocre_container *forever; /* It only exits when it is killed */

/* The images of the test. They are removed at the end of it, because a container uses its image until then. */
static char created_images[2][32];

void setUp(void)
{
	context = NULL;
	hello_world = NULL;
	forever = NULL;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);

	write_image(context, "sleep", sleep_wasm, sizeof(sleep_wasm));

	hello_world = ocre_context_create_container(context, "hello-world", "hello", false, NULL, NULL);
	forever = ocre_context_create_container(context, "sleep", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(hello_world);
	TEST_ASSERT_NOT_NULL(forever);
}

void tearDown(void)
{
	/* These fail if the container is not running, which is fine */

	ocre_container_kill(hello_world, NULL);
	ocre_container_kill(forever, NULL);
	ocre_container_wait(hello_world, NULL, -1, NULL);
	ocre_container_wait(forever, NULL, -1, NULL);

	/* A test can remove a container by itself, and set it to NULL */

	int rc_hello_world = hello_world ? ocre_context_remove_container(context, hello_world, NULL) : 0;
	int rc_forever = forever ? ocre_context_remove_container(context, forever, NULL) : 0;

	remove_image(context, "sleep");

	for (size_t i = 0; i < sizeof(created_images) / sizeof(created_images[0]); i++) {
		if (created_images[i][0]) {
			ocre_context_remove_image(context, created_images[i], NULL);
			created_images[i][0] = '\0';
		}
	}

	int rc_context = ocre_destroy_context(context);
	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(0, rc_hello_world);
	TEST_ASSERT_EQUAL_INT(0, rc_forever);
	TEST_ASSERT_EQUAL_INT(0, rc_context);
}

void test_ocre_container_status_null(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(NULL));
}

void test_ocre_container_status(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(forever));

	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

	/* Kill the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, NULL, -1, NULL));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(forever));
}

void test_ocre_container_restart(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(hello_world));

	/* Run hello_world */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(hello_world));

	/* Run again */

	status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(hello_world));
}

void test_ocre_container_kill(void)
{
	/* Run the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

	/* Kill the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));

	/* Wait for the container to stop */

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, &status, -1, NULL));

	/* The exit status should indicate that it was killed */

	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));

	/* Get status */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(forever));
}

void test_ocre_container_start_running(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));

	/* It is already running, so it cannot be started again */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(forever, NULL));

	/* The running container should not be affected */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, forever, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, NULL, -1, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(forever));
}

void test_ocre_container_destroy(void)
{
	/* Start the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

	/* It is not possible to remove it while it is running */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));
	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

	/* But it is after it stops */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, forever, NULL));
	forever = NULL;

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

void test_ocre_container_get_image_null(void)
{
	TEST_ASSERT_NULL(ocre_container_get_image(NULL));
}

void test_ocre_container_get_image_forever(void)
{
	TEST_ASSERT_EQUAL_STRING("sleep", ocre_container_get_image(forever));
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
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_pause(NULL, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_unpause(NULL, NULL));
}

void test_ocre_container_pause_unpause_wamr(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_pause(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_unpause(forever, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_PAUSED, ocre_container_get_status(forever));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_pause(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), status);

	/* It can also end while it is paused, and the next time it is not paused */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), status);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(forever, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM), status);
}

void test_ocre_container_stop_null(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop(NULL, NULL));
}

void test_ocre_container_stop_wamr(void)
{
	/* A container that is not running cannot be stopped */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop(forever, NULL));

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));
		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

		/* It has no handler for the signal, so it ends */

		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(forever, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(forever, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM), status);
		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(forever));
	}
}

static struct ocre_container *create_from_bytes(const char *image, const uint8_t *data, size_t size,
						const struct ocre_container_args *args)
{
	char *name = created_images[created_images[0][0] ? 1 : 0];

	TEST_ASSERT_EQUAL_INT_MESSAGE('\0', name[0], "Too many images in the same test");
	write_image(context, image, data, size);
	snprintf(name, sizeof(created_images[0]), "%s", image);

	struct ocre_container *container = ocre_context_create_container(context, image, NULL, true, args, NULL);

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

	struct ocre_container *container = create_from_bytes("main", module, sizeof(module), NULL);

	for (int i = 0; i < 2; i++) {
		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
		TEST_ASSERT_EQUAL_INT(42, OCRE_WEXITSTATUS(status));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The arguments also reach a main function without _start, and it can end the program with exit() */
void test_ocre_container_main_exits(void)
{
	/* (module (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32))) (memory (export "memory") 1)
	 *   (func (export "main") (param i32 i32) (result i32)
	 *     (call $exit (i32.sub (local.get 0) (i32.const 1))) (i32.const 9)))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0b, 0x02, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x02,
		0x7f, 0x7f, 0x01, 0x7f, 0x02, 0x24, 0x01, 0x16, 0x77, 0x61, 0x73, 0x69, 0x5f, 0x73, 0x6e, 0x61, 0x70,
		0x73, 0x68, 0x6f, 0x74, 0x5f, 0x70, 0x72, 0x65, 0x76, 0x69, 0x65, 0x77, 0x31, 0x09, 0x70, 0x72, 0x6f,
		0x63, 0x5f, 0x65, 0x78, 0x69, 0x74, 0x00, 0x00, 0x03, 0x02, 0x01, 0x01, 0x05, 0x03, 0x01, 0x00, 0x01,
		0x07, 0x11, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x04, 0x6d, 0x61, 0x69, 0x6e,
		0x00, 0x01, 0x0a, 0x0d, 0x01, 0x0b, 0x00, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x00, 0x41, 0x09, 0x0b,
	};
	const struct ocre_container_args args = {.argv = (const char *[]){"one", "two", "three", NULL}};
	struct ocre_container *container = create_from_bytes("main-exits", module, sizeof(module), &args);

	for (int i = 0; i < 2; i++) {
		int status = -1;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(3, 0), status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_main_without_result(void)
{
	/* (module (memory (export "memory") 1) (func (export "main"))) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02,
		0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x02, 0x06, 'm',	'e',  'm',  'o',  'r',
		'y',  0x02, 0x00, 0x04, 'm',  'a',  'i',  'n',	0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("main", module, sizeof(module), NULL);

	/* The second time makes sure that the arguments of the container are not modified */

	for (int i = 0; i < 2; i++) {
		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_filesystem_twice(void)
{
	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", "filesystem", NULL},
	};

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world", NULL, false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_closed_connection(void)
{
	/* It writes to sockets that are not connected. A signal must not end this process, or the daemon. */

#ifdef __linux__
	/* Whoever has started this program can ignore it. Then nothing would happen in any case. */

	signal(SIGPIPE, SIG_DFL);
#endif

	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", "networking", NULL},
	};

	struct ocre_container *container = create_from_bytes("sockets", sockets_wasm, sizeof(sockets_wasm), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* A path in the working directory of the context. Mounts need an absolute one. */
static void working_path(char *out, size_t size, const char *path)
{
	const char *working_directory = ocre_context_get_working_directory(context);
	char cwd[192] = "";

#ifndef __ZEPHYR__
	if (working_directory[0] != '/') {
		TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd) - 1));
		strcat(cwd, "/");
	}
#endif

	TEST_ASSERT_LESS_THAN_INT((int)size, snprintf(out, size, "%s%s/%s", cwd, working_directory, path));
}

void test_ocre_container_mount(void)
{
	/* Exits with the length of the name of the first directory that is available to the container:
	 *
	 * (module
	 *   (import "wasi_snapshot_preview1" "fd_prestat_get" (func (param i32 i32) (result i32)))
	 *   (import "wasi_snapshot_preview1" "proc_exit" (func (param i32)))
	 *   (memory (export "memory") 1)
	 *   (func (export "_start")
	 *     (drop (call 0 (i32.const 3) (i32.const 0)))
	 *     (call 1 (i32.load (i32.const 4)))))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0e, 0x03, 0x60, 0x02, 0x7f, 0x7f, 0x01, 0x7f,
		0x60, 0x01, 0x7f, 0x00, 0x60, 0x00, 0x00, 0x02, 0x4c, 0x02, 0x16, 0x77, 0x61, 0x73, 0x69, 0x5f, 0x73,
		0x6e, 0x61, 0x70, 0x73, 0x68, 0x6f, 0x74, 0x5f, 0x70, 0x72, 0x65, 0x76, 0x69, 0x65, 0x77, 0x31, 0x0e,
		0x66, 0x64, 0x5f, 0x70, 0x72, 0x65, 0x73, 0x74, 0x61, 0x74, 0x5f, 0x67, 0x65, 0x74, 0x00, 0x00, 0x16,
		0x77, 0x61, 0x73, 0x69, 0x5f, 0x73, 0x6e, 0x61, 0x70, 0x73, 0x68, 0x6f, 0x74, 0x5f, 0x70, 0x72, 0x65,
		0x76, 0x69, 0x65, 0x77, 0x31, 0x09, 0x70, 0x72, 0x6f, 0x63, 0x5f, 0x65, 0x78, 0x69, 0x74, 0x00, 0x01,
		0x03, 0x02, 0x01, 0x02, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f,
		0x72, 0x79, 0x02, 0x00, 0x06, 0x5f, 0x73, 0x74, 0x61, 0x72, 0x74, 0x00, 0x02, 0x0a, 0x12, 0x01, 0x10,
		0x00, 0x41, 0x03, 0x41, 0x00, 0x10, 0x00, 0x1a, 0x41, 0x04, 0x28, 0x02, 0x00, 0x10, 0x01, 0x0b,
	};

	/* The source always exists on the host, but the destination does not. Zephyr has no directory "/". */

	char mount[300];

	working_path(mount, sizeof(mount) - strlen(":/ocre-test-mount"), "images");
	strcat(mount, ":/ocre-test-mount");

	const struct ocre_container_args args = {.mounts = (const char *[]){mount, NULL}};

	struct ocre_container *container = create_from_bytes("mount", module, sizeof(module), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(strlen("/ocre-test-mount"), OCRE_WEXITSTATUS(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The program already runs before its main function, so it must be possible to kill it there. Nobody else may wait for
 * it: with NuttX and Zephyr, nothing would work anymore.
 */
void test_ocre_container_endless_start_function(void)
{
	/* (module (memory (export "memory") 1) (start $first) (func $first (loop (br 0))) (func (export "_start"))) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x03,
		0x02, 0x00, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',  'e',  'm',  'o',
		'r',  'y',  0x02, 0x00, 0x06, '_',  's',  't',	'a',  'r',  't',  0x00, 0x01, 0x08, 0x01, 0x00,
		0x0a, 0x0c, 0x02, 0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b, 0x02, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("start-loop", module, sizeof(module), NULL);
	int status;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), status);

	/* There is no handler for this signal */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM), status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* It can also end there. Then the main function does not run anymore. */
void test_ocre_container_start_function_ends(void)
{
	/* (module (memory (export "memory") 1) (start $first) (func $first (unreachable)) (func (export "_start"))) */

	static const uint8_t error[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03,
		0x03, 0x02, 0x00, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',  'e',
		'm',  'o',  'r',  'y',	0x02, 0x00, 0x06, '_',	's',  't',  'a',  'r',	't',  0x00, 0x01,
		0x08, 0x01, 0x00, 0x0a, 0x08, 0x02, 0x03, 0x00, 0x00, 0x0b, 0x02, 0x00, 0x0b,
	};

	/* (module (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32))) (memory (export "memory") 1)
	 *   (start $first) (func $first (call $exit (i32.const 5))) (func (export "_start") (unreachable)))
	 */

	static const uint8_t exits[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x60, 0x01, 0x7f, 0x00,
		0x60, 0x00, 0x00, 0x02, 0x24, 0x01, 0x16, 'w',	'a',  's',  'i',  '_',	's',  'n',  'a',
		'p',  's',  'h',  'o',	't',  '_',  'p',  'r',	'e',  'v',  'i',  'e',	'w',  '1',  0x09,
		'p',  'r',  'o',  'c',	'_',  'e',  'x',  'i',	't',  0x00, 0x00, 0x03, 0x03, 0x02, 0x01,
		0x01, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',  'e',	'm',  'o',  'r',
		'y',  0x02, 0x00, 0x06, '_',  's',  't',  'a',	'r',  't',  0x00, 0x02, 0x08, 0x01, 0x01,
		0x0a, 0x0c, 0x02, 0x06, 0x00, 0x41, 0x05, 0x10, 0x00, 0x0b, 0x03, 0x00, 0x00, 0x0b,
	};
	int status;
	struct ocre_container *container = create_from_bytes("start-error", error, sizeof(error), NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT), status);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	container = create_from_bytes("start-exit", exits, sizeof(exits), NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(5, 0), status);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_kill_right_after_start(void)
{
	/* (module (memory (export "memory") 1) (func (export "_start") (loop br 0))) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00,
		0x03, 0x02, 0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',
		'e',  'm',  'o',  'r',	'y',  0x02, 0x00, 0x06, '_',  's',  't',  'a',	'r',  't',
		0x00, 0x00, 0x0a, 0x09, 0x01, 0x07, 0x00, 0x03, 0x40, 0x0c, 0x00, 0x0b, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("loop", module, sizeof(module), NULL);

	for (int i = 0; i < 100; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

		/* Do not use ocre_container_wait(), because it would block forever if the kill was lost */

		for (int j = 0; j < 500 && ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING; j++) {
			usleep(10000);
		}

		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_recursion(void)
{
	/* Calls itself forever:
	 *
	 * (module
	 *   (memory (export "memory") 1)
	 *   (func (export "_start") (drop (call 1 (i32.const 0))))
	 *   (func (param i32) (result i32)
	 *     (i32.add (call 1 (local.get 0)) (i32.const 1))))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02, 0x60, 0x00, 0x00, 0x60,
		0x01, 0x7f, 0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x01, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07,
		0x13, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x06, 0x5f, 0x73, 0x74,
		0x61, 0x72, 0x74, 0x00, 0x00, 0x0a, 0x13, 0x02, 0x07, 0x00, 0x41, 0x00, 0x10, 0x01, 0x1a,
		0x0b, 0x09, 0x00, 0x20, 0x00, 0x10, 0x01, 0x41, 0x01, 0x6a, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("recursion", module, sizeof(module), NULL);

	/* It is aborted, and the others, which can be in the same process, are not affected */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(forever, NULL));

	for (int i = 0; i < 3; i++) {
		int status = 0;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_NOT_EQUAL_INT(0, status);
	}

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* On Linux, this is not an option */
#ifndef CONFIG_OCRE_INTERPRETER_STACK_SIZE
#define CONFIG_OCRE_INTERPRETER_STACK_SIZE (64 * 1024)
#endif

/* The number of nested calls that has to be possible depends on the stack of the interpreter */
void test_ocre_container_nested_calls(void)
{
	/* The second function calls itself as many times as its argument says. The number has two bytes, and is set
	 * below:
	 *
	 * (module
	 *   (memory (export "memory") 1)
	 *   (func (export "_start") (drop (call 1 (i32.const 0))))
	 *   (func (param i32) (result i32)
	 *     (if (result i32) (i32.eqz (local.get 0))
	 *       (then (i32.const 0))
	 *       (else (i32.add (call 1 (i32.sub (local.get 0) (i32.const 1))) (i32.const 1))))))
	 */

	uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x09, 0x02, 0x60, 0x00, 0x00, 0x60, 0x01, 0x7f,
		0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x01, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 0x6d,
		0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x06, 0x5f, 0x73, 0x74, 0x61, 0x72, 0x74, 0x00, 0x00, 0x0a,
		0x20, 0x02, 0x08, 0x00, 0x41, 0x80, 0x00, 0x10, 0x01, 0x1a, 0x0b, 0x15, 0x00, 0x20, 0x00, 0x45, 0x04,
		0x7f, 0x41, 0x00, 0x05, 0x20, 0x00, 0x41, 0x01, 0x6b, 0x10, 0x01, 0x41, 0x01, 0x6a, 0x0b, 0x0b,
	};
	const size_t position = 56;

	/* Each call of such a small function needs less than 256 bytes */

	const unsigned int calls = CONFIG_OCRE_INTERPRETER_STACK_SIZE / 256;

	TEST_ASSERT_LESS_THAN(8192, calls);
	module[position] |= calls & 0x7f;
	module[position + 1] = calls >> 7;

	struct ocre_container *container = create_from_bytes("calls", module, sizeof(module), NULL);
	int status = -1;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_resolve_name(void)
{
	/* This is what needs the largest stack in the host: check posix/getaddrinfo.c. The exit code is zero if there
	 * is at least one address:
	 *
	 * (module
	 *   (import "wasi_snapshot_preview1" "sock_addr_resolve" (func (param i32 i32 i32 i32 i32 i32) (result i32)))
	 *   (import "wasi_snapshot_preview1" "proc_exit" (func (param i32)))
	 *   (memory (export "memory") 1)
	 *   (data (i32.const 16) "localhost")
	 *   (func (export "_start")
	 *     (call 1
	 *       (i32.or
	 *         (call 0 (i32.const 16) (i32.const 32) (i32.const 48) (i32.const 256) (i32.const 8) (i32.const 80))
	 *         (i32.eqz (i32.load (i32.const 80)))))))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x12, 0x03, 0x60, 0x06, 0x7f, 0x7f, 0x7f,
		0x7f, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x01, 0x7f, 0x00, 0x60, 0x00, 0x00, 0x02, 0x4f, 0x02, 0x16,
		0x77, 0x61, 0x73, 0x69, 0x5f, 0x73, 0x6e, 0x61, 0x70, 0x73, 0x68, 0x6f, 0x74, 0x5f, 0x70, 0x72,
		0x65, 0x76, 0x69, 0x65, 0x77, 0x31, 0x11, 0x73, 0x6f, 0x63, 0x6b, 0x5f, 0x61, 0x64, 0x64, 0x72,
		0x5f, 0x72, 0x65, 0x73, 0x6f, 0x6c, 0x76, 0x65, 0x00, 0x00, 0x16, 0x77, 0x61, 0x73, 0x69, 0x5f,
		0x73, 0x6e, 0x61, 0x70, 0x73, 0x68, 0x6f, 0x74, 0x5f, 0x70, 0x72, 0x65, 0x76, 0x69, 0x65, 0x77,
		0x31, 0x09, 0x70, 0x72, 0x6f, 0x63, 0x5f, 0x65, 0x78, 0x69, 0x74, 0x00, 0x01, 0x03, 0x02, 0x01,
		0x02, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79,
		0x02, 0x00, 0x06, 0x5f, 0x73, 0x74, 0x61, 0x72, 0x74, 0x00, 0x02, 0x0a, 0x1e, 0x01, 0x1c, 0x00,
		0x41, 0x10, 0x41, 0x20, 0x41, 0x30, 0x41, 0x80, 0x02, 0x41, 0x08, 0x41, 0xd0, 0x00, 0x10, 0x00,
		0x41, 0xd0, 0x00, 0x28, 0x02, 0x00, 0x45, 0x72, 0x10, 0x01, 0x0b, 0x0b, 0x0f, 0x01, 0x00, 0x41,
		0x10, 0x0b, 0x09, 0x6c, 0x6f, 0x63, 0x61, 0x6c, 0x68, 0x6f, 0x73, 0x74,
	};

	const struct ocre_container_args args = {.capabilities = (const char *[]){"networking", NULL}};

	struct ocre_container *container = create_from_bytes("resolve", module, sizeof(module), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_trap(void)
{
	/* (module (memory (export "memory") 1) (func (export "_start") unreachable)) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02, 0x01,
		0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',  'e',	'm',  'o',  'r',  'y',	0x02,
		0x00, 0x06, '_',  's',	't',  'a',  'r',  't',	0x00, 0x00, 0x0a, 0x05, 0x01, 0x03, 0x00, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("trap", module, sizeof(module), NULL);

	int status = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_ABORT, OCRE_WTERMSIG(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_start_and_wait(void)
{
	int status = -1;

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start_and_wait(NULL, &status, -1, NULL));

	/* It has already ended */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start_and_wait(hello_world, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, 0), status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start_and_wait(hello_world, NULL, -1, NULL));

	/* It is already removed, so nobody else can tell the exit code */

	const struct ocre_container_args args = {.auto_remove = true};
	struct ocre_container *removed =
		ocre_context_create_container(context, "return1", "removed", false, &args, NULL);
	TEST_ASSERT_NOT_NULL(removed);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start_and_wait(removed, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "removed", NULL));

	/* A detached container still runs */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start_and_wait(forever, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(forever));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start_and_wait(forever, &status, -1, NULL));
}

/* On Zephyr, this depends on the memory reserved for the cache of the files */
void test_open_files_at_the_same_time(void)
{
	char path[4][256];
	int fd[4];

	for (int i = 0; i < 4; i++) {
		snprintf(path[i], sizeof(path[i]), "%s/images/file%d", ocre_context_get_working_directory(context), i);
		fd[i] = open(path[i], O_WRONLY | O_CREAT | O_TRUNC, 0644);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd[i]);
	}

	for (int i = 0; i < 4; i++) {
		TEST_ASSERT_EQUAL_INT(0, close(fd[i]));
		TEST_ASSERT_EQUAL_INT(0, unlink(path[i]));
	}
}

static void container_directory(char *out, size_t size, struct ocre_container *container)
{
	char path[128];

	snprintf(path, sizeof(path), "containers/%s/rootfs", ocre_container_get_id(container));
	working_path(out, size, path);
}

static bool host_exists(const char *directory, const char *file)
{
	char path[320];

	snprintf(path, sizeof(path), "%s/%s", directory, file);

	int fd = open(path, O_RDONLY);
	if (fd >= 0) {
		close(fd);
	}

	return fd >= 0;
}

static void host_check_content(const char *directory, const char *file, const char *content)
{
	char path[320];
	char buffer[16] = {0};

	snprintf(path, sizeof(path), "%s/%s", directory, file);

	int fd = open(path, O_RDONLY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(strlen(content), read(fd, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
	TEST_ASSERT_EQUAL_STRING(content, buffer);
}

static void remove_mount_source(const char *directory)
{
	static const char *const files[] = {"in.txt", "out.txt", "root.txt", "f.txt", "sub/f.txt"};
	char path[320];

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", directory, files[i]);
		unlink(path);
	}

	snprintf(path, sizeof(path), "%s/sub", directory);
	rmdir(path);
	rmdir(directory);
}

static void host_write(const char *directory, const char *file, const char *content)
{
	char path[320];

	snprintf(path, sizeof(path), "%s/%s", directory, file);

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(strlen(content), write(fd, content, strlen(content)));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

static void create_mount_source(char *directory, size_t size)
{
	working_path(directory, size, "files-test");

	/* Left by a test that failed */

	remove_mount_source(directory);
	TEST_ASSERT_EQUAL_INT(0, mkdir(directory, 0755));

	host_write(directory, "in.txt", "ping");

	/* The container truncates this file, so nothing of the old content can be left */

	host_write(directory, "out.txt", "old content");
}

static void run_files_with_mount(const char **capabilities)
{
	char directory[256];
	char mount[300];

	create_mount_source(directory, sizeof(directory));
	snprintf(mount, sizeof(mount), "%s:/data", directory);

	const struct ocre_container_args args = {
		.capabilities = capabilities,
		.mounts = (const char *[]){mount, NULL},
	};

	struct ocre_container *container = create_from_bytes("files", files_wasm, sizeof(files_wasm), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	host_check_content(directory, "out.txt", "pong");
	TEST_ASSERT_TRUE(host_exists(directory, "sub/f.txt"));
	TEST_ASSERT_FALSE(host_exists(directory, "f.txt"));

	/* With the filesystem capability, the root of the container is its own directory, not the mount */

	char own[256];
	container_directory(own, sizeof(own), container);
	TEST_ASSERT_FALSE(host_exists(directory, "root.txt"));
	TEST_ASSERT_EQUAL(capabilities != NULL, host_exists(own, "root.txt"));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_mount_source(directory);
}

void test_ocre_container_files_in_mount(void)
{
	run_files_with_mount(NULL);
}

void test_ocre_container_files_in_mount_and_filesystem(void)
{
	run_files_with_mount((const char *[]){"filesystem", NULL});
}

void test_ocre_container_not_executed(void)
{
	const struct ocre_container_args missing = {.mounts = (const char *[]){"/does/not/exist:/mnt", NULL}};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "hello-world", NULL, true, &missing, NULL));

	/* The runtime engine opens the directories after the container is started, so the start succeeds */

	char directory[256];
	char mount[300];
	const struct ocre_container_args args = {.mounts = (const char *[]){mount, NULL}};

	create_mount_source(directory, sizeof(directory));
	snprintf(mount, sizeof(mount), "%s:/mnt", directory);

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	remove_mount_source(directory);

	int status = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_EXIT_CODE_NOT_EXECUTED, OCRE_WEXITSTATUS(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* Nobody reads the output, which has no space for the reason. The start must not wait for this forever. */

	int output[2];
	static const char filler[512];

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, output));

	const int flags = fcntl(output[1], F_GETFL, 0);

	TEST_ASSERT_EQUAL_INT(0, fcntl(output[1], F_SETFL, flags | O_NONBLOCK));

	for (size_t size = sizeof(filler); size; size /= 2) {
		while (write(output[1], filler, size) > 0) {
		}
	}

	TEST_ASSERT_EQUAL_INT(0, fcntl(output[1], F_SETFL, flags));
	create_mount_source(directory, sizeof(directory));

	const struct ocre_container_args full = {.mounts = args.mounts, .stderr_fd = output[1]};

	snprintf(mount, sizeof(mount), "%s:/mnt", directory);
	container = ocre_context_create_container(context, "hello-world", NULL, true, &full, NULL);
	TEST_ASSERT_NOT_NULL(container);
	remove_mount_source(directory);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_EXIT_CODE_NOT_EXECUTED, OCRE_WEXITSTATUS(status));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	close(output[0]);
	close(output[1]);
}

void test_ocre_container_volume(void)
{
	char directory[256];

	working_path(directory, sizeof(directory), "volumes/test-volume");

	/* Left by a test that failed */

	remove_mount_source(directory);

	const struct ocre_container_args args = {.mounts = (const char *[]){"test-volume:/data", NULL}};

	struct ocre_container *first = create_from_bytes("files", files_wasm, sizeof(files_wasm), &args);

	/* The volume is new, so there is no in.txt in it (see apps/files.c) */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(first, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(first, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_HEX(1, OCRE_WEXITSTATUS(status));

	/* The volume is still there without the container, and the next one can use it. It cannot create the directory
	 * again. */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, first, NULL));
	host_check_content(directory, "out.txt", "pong");

	struct ocre_container *second = create_from_bytes("files2", files_wasm, sizeof(files_wasm), &args);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(second, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(second, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_HEX(1 | 8, OCRE_WEXITSTATUS(status));

	/* It cannot be removed while there is a container that uses it, even if it does not run */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_volume(context, "test-volume", NULL));
	host_check_content(directory, "out.txt", "pong");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, second, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_volume(context, "test-volume", NULL));
	TEST_ASSERT_FALSE(host_exists(directory, "out.txt"));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_volume(context, "test-volume", NULL));
}

void test_ocre_container_filesystem_isolated(void)
{
	/* The first one is running when the second one starts, and waits for go.txt in its own directory, which is
	 * written after the second one has run. Then it writes late.txt. Each one must only see its own directory. */

	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args late_args = {
		.capabilities = capabilities,
		.argv = (const char *[]){"late", NULL},
	};
	const struct ocre_container_args other_args = {.capabilities = capabilities};

	/* It does not wait forever, so everything that needs much time, such as writing the images, comes before */

	struct ocre_container *late = create_from_bytes("late", files_wasm, sizeof(files_wasm), &late_args);
	struct ocre_container *other = create_from_bytes("other", files_wasm, sizeof(files_wasm), &other_args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(late, NULL));

	char late_directory[256];
	container_directory(late_directory, sizeof(late_directory), late);

	for (int i = 0; i < 500 && !host_exists(late_directory, "ready.txt"); i++) {
		usleep(10000);
	}

	TEST_ASSERT_TRUE(host_exists(late_directory, "ready.txt"));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(other, NULL));

	/* Nothing is mounted at /data, so the first five steps fail (see apps/files.c). The one in the root works. */

	int other_status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(other, &other_status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(other_status));
	TEST_ASSERT_EQUAL_HEX(0x1f, OCRE_WEXITSTATUS(other_status));

	char other_directory[256];
	container_directory(other_directory, sizeof(other_directory), other);

	host_write(late_directory, "go.txt", "go");

	int late_status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(late, &late_status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, late_status);

	TEST_ASSERT_TRUE(host_exists(other_directory, "root.txt"));
	TEST_ASSERT_TRUE(host_exists(late_directory, "late.txt"));
	TEST_ASSERT_FALSE(host_exists(late_directory, "root.txt"));
	TEST_ASSERT_FALSE(host_exists(other_directory, "late.txt"));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, late, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, other, NULL));
}

void test_ocre_container_shared_heap(void)
{
	/* Each container adds one to what the other one left there. It can have any value at the beginning. */

	const char *capabilities[] = {"ocre:shared_heap", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities};
	struct ocre_container *containers[] = {
		create_from_bytes("a", shared_heap_wasm, sizeof(shared_heap_wasm), &args),
		create_from_bytes("b", shared_heap_wasm, sizeof(shared_heap_wasm), &args),
	};
	int previous = -1;

	for (int i = 0; i < 4; i++) {
		int status = -1;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i % 2], NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(containers[i % 2], &status, -1, NULL));
		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));

		if (i > 0) {
			TEST_ASSERT_EQUAL_INT((previous + 1) % 256, OCRE_WEXITSTATUS(status));
		}

		previous = OCRE_WEXITSTATUS(status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[0], NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[1], NULL));
}

/* The memory of the program is so large that it reaches the addresses of the shared heap. The program must not run
 * without it. On a small system, there is not enough memory in the first place.
 */
void test_ocre_container_shared_heap_not_attached(void)
{
	/* (module (memory (export "memory") 65535) (func (export "_start"))) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00,
		0x00, 0x03, 0x02, 0x01, 0x00, 0x05, 0x05, 0x01, 0x00, 0xff, 0xff, 0x03, 0x07,
		0x13, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x06, 0x5f,
		0x73, 0x74, 0x61, 0x72, 0x74, 0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b,
	};
	const struct ocre_container_args args = {.capabilities = (const char *[]){"ocre:shared_heap", NULL}};
	struct ocre_container *container = create_from_bytes("large", module, sizeof(module), &args);
	int status = -1;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(127, 0), status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The threads that a container creates. Check apps/threads_wasm.h. */
void test_ocre_container_threads(void)
{
	const struct ocre_container_args args = {.argv = (const char *[]){"all", NULL}};
	struct ocre_container *container = create_from_bytes("threads", threads_wasm, sizeof(threads_wasm), &args);

	/* Each time, it creates threads until there are no more. So the ones of the last time must be free again. */

	for (int i = 0; i < 3; i++) {
		int status = -1;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_threads_stop_and_kill(void)
{
	struct ocre_container *container = create_from_bytes("threads", threads_wasm, sizeof(threads_wasm), NULL);

	for (int i = 0; i < 2; i++) {
		int status = -1;

		/* It only exits because of the signal after its thread is running */

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, status);

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		usleep(100000);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_container_status_null);
	RUN_TEST(test_ocre_container_status);
	RUN_TEST(test_ocre_container_restart);
	RUN_TEST(test_ocre_container_kill);
	RUN_TEST(test_ocre_container_start_running);
	RUN_TEST(test_ocre_container_destroy);
	RUN_TEST(test_ocre_container_get_image_null);
	RUN_TEST(test_ocre_container_get_image_forever);
	RUN_TEST(test_ocre_container_get_id_null);
	RUN_TEST(test_ocre_container_get_id_hello);
	RUN_TEST(test_ocre_container_pause_unpause_null);
	RUN_TEST(test_ocre_container_pause_unpause_wamr);
	RUN_TEST(test_ocre_container_stop_null);
	RUN_TEST(test_ocre_container_stop_wamr);
	RUN_TEST(test_ocre_container_main_without_start);
	RUN_TEST(test_ocre_container_main_exits);
	RUN_TEST(test_ocre_container_main_without_result);
	RUN_TEST(test_ocre_container_filesystem_twice);
	RUN_TEST(test_ocre_container_mount);
	RUN_TEST(test_ocre_container_endless_start_function);
	RUN_TEST(test_ocre_container_start_function_ends);
	RUN_TEST(test_ocre_container_kill_right_after_start);
	RUN_TEST(test_ocre_container_recursion);
	RUN_TEST(test_ocre_container_nested_calls);
	RUN_TEST(test_ocre_container_resolve_name);
	RUN_TEST(test_ocre_container_closed_connection);
	RUN_TEST(test_ocre_container_trap);
	RUN_TEST(test_ocre_container_start_and_wait);
	RUN_TEST(test_open_files_at_the_same_time);
	RUN_TEST(test_ocre_container_files_in_mount);
	RUN_TEST(test_ocre_container_files_in_mount_and_filesystem);
	RUN_TEST(test_ocre_container_not_executed);
	RUN_TEST(test_ocre_container_volume);
	RUN_TEST(test_ocre_container_filesystem_isolated);
	RUN_TEST(test_ocre_container_shared_heap);
	RUN_TEST(test_ocre_container_shared_heap_not_attached);
	RUN_TEST(test_ocre_container_threads);
	RUN_TEST(test_ocre_container_threads_stop_and_kill);
	return UNITY_END();
}
