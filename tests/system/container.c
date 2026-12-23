/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

#include "apps/api_wasm.h"
#include "apps/escape_wasm.h"
#include "apps/files_wasm.h"
#include "apps/listen_wasm.h"
#include "apps/sockets_wasm.h"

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
struct ocre_container *hello_world;
struct ocre_container *blinky;

/* The images written by the test. They are removed at the end of it, because without a daemon the image is only loaded
 * when the container starts. */
static char created_images[2][256];

void setUp(void)
{
	const struct ocre_container_args args = {
		.capabilities =
			(const char *[]){
				OCRE_API_CAPABILITY,
				NULL,
			},
	};

	context = NULL;
	hello_world = NULL;
	blinky = NULL;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(context);

	hello_world = ocre_context_create_container(context, "hello-world.wasm", "wamr/wasip1", "hello", false, false,
						    NULL, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	blinky = ocre_context_create_container(context, LONG_RUNNING_IMAGE, "wamr/wasip1", NULL, true, false, &args,
					       STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(hello_world);
	TEST_ASSERT_NOT_NULL(blinky);
}

void tearDown(void)
{
	/* These fail if the container is not running, which is fine */

	ocre_container_kill(hello_world);
	ocre_container_kill(blinky);
	ocre_container_wait(hello_world, NULL);
	ocre_container_wait(blinky, NULL);

	/* A test can remove a container by itself, and set it to NULL */

	int rc_hello_world = hello_world ? ocre_context_remove_container(context, hello_world) : 0;
	int rc_blinky = blinky ? ocre_context_remove_container(context, blinky) : 0;
	int rc_context = ocre_destroy_context(context);
	ocre_deinitialize();

	for (size_t i = 0; i < sizeof(created_images) / sizeof(created_images[0]); i++) {
		if (created_images[i][0]) {
			unlink(created_images[i]);
			created_images[i][0] = '\0';
		}
	}

	TEST_ASSERT_EQUAL_INT(0, rc_hello_world);
	TEST_ASSERT_EQUAL_INT(0, rc_blinky);
	TEST_ASSERT_EQUAL_INT(0, rc_context);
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

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(hello_world));

	/* Run again */

	status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status));
	TEST_ASSERT_EQUAL_INT(0, status);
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

	/* The exit status should indicate that it was killed */

	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));

	/* Get status */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(blinky));
}

void test_ocre_container_start_running(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));

	/* It is already running, so it cannot be started again */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(blinky));

	/* The running container should not be affected */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, blinky));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(blinky));
}

void test_ocre_container_destroy(void)
{
	/* Start blinky */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	/* It is not possible to remove it while it is running */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, blinky));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));
	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

	/* But it is after it stops */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(blinky));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(blinky, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, blinky));
	blinky = NULL;

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

void test_ocre_container_get_image_null(void)
{
	TEST_ASSERT_NULL(ocre_container_get_image(NULL));
}

void test_ocre_container_get_image_blinky(void)
{
	TEST_ASSERT_EQUAL_STRING(LONG_RUNNING_IMAGE, ocre_container_get_image(blinky));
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
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));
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
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));
}

static struct ocre_container *create_from_bytes(const char *image, const uint8_t *data, size_t size,
						const struct ocre_container_args *args)
{
	char *path = created_images[created_images[0][0] ? 1 : 0];

	TEST_ASSERT_EQUAL_INT_MESSAGE('\0', path[0], "Too many images in the same test");
	snprintf(path, sizeof(created_images[0]), "%s/images/%s", ocre_context_get_working_directory(context), image);

	/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL(size, write(fd, data, size));
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	struct ocre_container *container =
		ocre_context_create_container(context, image, NULL, NULL, true, false, args, -1, -1, -1);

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
		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
		TEST_ASSERT_EQUAL_INT(42, OCRE_WEXITSTATUS(status));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_main_without_result(void)
{
	/* (module (memory (export "memory") 1) (func (export "main"))) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02,
		0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x02, 0x06, 'm',	'e',  'm',  'o',  'r',
		'y',  0x02, 0x00, 0x04, 'm',  'a',  'i',  'n',	0x00, 0x00, 0x0a, 0x04, 0x01, 0x02, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("main.wasm", module, sizeof(module), NULL);

	/* The second time makes sure that the arguments of the container are not modified */

	for (int i = 0; i < 2; i++) {
		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_EQUAL_INT(0, status);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_filesystem_twice(void)
{
	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", "filesystem", NULL},
	};

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, NULL, false, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

#ifndef __ZEPHYR__
void test_ocre_container_closed_connection(void)
{
	/* It writes to sockets that are not connected. This only fails there: a signal must not end this process, or
	 * the daemon.
	 */

	const struct ocre_container_args args = {
		.capabilities = (const char *[]){"filesystem", "networking", NULL},
	};

	struct ocre_container *container = create_from_bytes("sockets.wasm", sockets_wasm, sizeof(sockets_wasm), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}
#endif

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

static void container_directory(char *out, size_t size, struct ocre_container *container)
{
	char path[128];

	snprintf(path, sizeof(path), "containers/%s/rootfs", ocre_container_get_id(container));
	working_path(out, size, path);
}

/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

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

/* Creates the directory to mount, with in.txt in it */

static void create_mount_source(char *directory, size_t size)
{
	char path[320];

	working_path(directory, size, "files-test");

	/* Left by a test that failed */

	remove_mount_source(directory);
	TEST_ASSERT_EQUAL_INT(0, mkdir(directory, 0755));

	snprintf(path, sizeof(path), "%s/in.txt", directory);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(4, write(fd, "ping", 4));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

/* Runs apps/files.c with a directory mounted at /data, and checks what it did there */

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

	struct ocre_container *container = create_from_bytes("files.wasm", files_wasm, sizeof(files_wasm), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	host_check_content(directory, "out.txt", "pong");
	TEST_ASSERT_TRUE(host_exists(directory, "sub/f.txt"));
	TEST_ASSERT_FALSE(host_exists(directory, "f.txt"));

	/* With the filesystem capability, the root of the container is its own directory, not the mount */

	char own[256];
	container_directory(own, sizeof(own), container);
	TEST_ASSERT_FALSE(host_exists(directory, "root.txt"));
	TEST_ASSERT_EQUAL(capabilities != NULL, host_exists(own, "root.txt"));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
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

void test_ocre_container_volume(void)
{
	char directory[256];

	working_path(directory, sizeof(directory), "volumes/test-volume");

	/* Left by a test that failed */

	remove_mount_source(directory);

	const struct ocre_container_args args = {.mounts = (const char *[]){"test-volume:/data", NULL}};

	struct ocre_container *first = create_from_bytes("files.wasm", files_wasm, sizeof(files_wasm), &args);

	/* The volume is new, so there is no in.txt in it (see apps/files.c) */

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(first));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(first, &status));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);

	/* The volume is still there without the container, and the next one can use it. It cannot create the directory
	 * again. */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, first));
	host_check_content(directory, "out.txt", "pong");

	/* The application truncates this file, so nothing of the old content can be left */

	char path[320];
	snprintf(path, sizeof(path), "%s/out.txt", directory);

	int fd = open(path, O_WRONLY | O_TRUNC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(11, write(fd, "old content", 11));
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	struct ocre_container *second = create_from_bytes("files2.wasm", files_wasm, sizeof(files_wasm), &args);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(second));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(second, &status));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1 | 8, 0), status);
	host_check_content(directory, "out.txt", "pong");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, second));
	remove_mount_source(directory);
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

	struct ocre_container *late = create_from_bytes("late.wasm", files_wasm, sizeof(files_wasm), &late_args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(late));

	char late_directory[256];
	container_directory(late_directory, sizeof(late_directory), late);

	for (int i = 0; i < 500 && !host_exists(late_directory, "ready.txt"); i++) {
		usleep(10000);
	}

	TEST_ASSERT_TRUE(host_exists(late_directory, "ready.txt"));

	struct ocre_container *other = create_from_bytes("other.wasm", files_wasm, sizeof(files_wasm), &other_args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(other));

	/* Nothing is mounted at /data, so the first five steps fail (see apps/files.c). The one in the root works. */

	int other_status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(other, &other_status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(other_status));
	TEST_ASSERT_EQUAL_HEX(0x1f, OCRE_WEXITSTATUS(other_status));

	char other_directory[256];
	char path[320];
	container_directory(other_directory, sizeof(other_directory), other);

	snprintf(path, sizeof(path), "%s/go.txt", late_directory);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(2, write(fd, "go", 2));
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	int late_status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(late, &late_status));
	TEST_ASSERT_EQUAL_INT(0, late_status);

	TEST_ASSERT_TRUE(host_exists(other_directory, "root.txt"));
	TEST_ASSERT_TRUE(host_exists(late_directory, "late.txt"));
	TEST_ASSERT_FALSE(host_exists(late_directory, "root.txt"));
	TEST_ASSERT_FALSE(host_exists(other_directory, "late.txt"));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, late));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, other));
}

/* Runs one of the images that try to do something that is not allowed, and tell with their exit code what went wrong */

static void run_attack(const char *image, const uint8_t *data, size_t size, const char **capabilities)
{
	const struct ocre_container_args args = {.capabilities = capabilities};
	struct ocre_container *container = create_from_bytes(image, data, size, &args);

	/* Next to the root directory of the container */

	char own[256];
	char directory[256];
	container_directory(own, sizeof(own), container);
	strcpy(directory, own);
	*strrchr(directory, '/') = '\0';

	char path[320];
	snprintf(path, sizeof(path), "%s/outside.txt", directory);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(6, write(fd, "secret", 6));
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(0, OCRE_WEXITSTATUS(status));

	host_check_content(directory, "outside.txt", "secret");
	TEST_ASSERT_FALSE(host_exists(directory, "new"));
	TEST_ASSERT_FALSE(host_exists(own, "stolen"));
	TEST_ASSERT_EQUAL_INT(0, unlink(path));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_stays_in_its_directory(void)
{
	run_attack("escape.wasm", escape_wasm, sizeof(escape_wasm), (const char *[]){"filesystem", NULL});
}

#if !defined(__ZEPHYR__) || defined(CONFIG_OCRE_NETWORKING)
void test_ocre_container_sockets_are_not_files(void)
{
	run_attack("sockets.wasm", sockets_wasm, sizeof(sockets_wasm),
		   (const char *[]){"filesystem", "networking", NULL});
}
#endif

void test_ocre_container_corrupted_heap(void)
{
	/* Overwrites all its memory before the main function is called. This includes the metadata of the heap that the
	 * runtime puts there, and uses for the arguments of main:
	 *
	 * (module
	 *   (memory (export "memory") 1)
	 *   (start 0)
	 *   (func
	 *     (local i32)
	 *     (loop
	 *       (i32.store (local.get 0) (i32.const -1))
	 *       (br_if 0
	 *         (i32.lt_u
	 *           (local.tee 0 (i32.add (local.get 0) (i32.const 4)))
	 *           (i32.shl (memory.size) (i32.const 16))))))
	 *   (func (export "main") (param i32 i32) (result i32) (i32.const 0)))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0a, 0x02, 0x60, 0x00, 0x00, 0x60,
		0x02, 0x7f, 0x7f, 0x01, 0x7f, 0x03, 0x03, 0x02, 0x00, 0x01, 0x05, 0x03, 0x01, 0x00, 0x01,
		0x07, 0x11, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x04, 0x6d, 0x61,
		0x69, 0x6e, 0x00, 0x01, 0x08, 0x01, 0x00, 0x0a, 0x24, 0x02, 0x1d, 0x01, 0x01, 0x7f, 0x03,
		0x40, 0x20, 0x00, 0x41, 0x7f, 0x36, 0x02, 0x00, 0x20, 0x00, 0x41, 0x04, 0x6a, 0x22, 0x00,
		0x3f, 0x00, 0x41, 0x10, 0x74, 0x49, 0x0d, 0x00, 0x0b, 0x0b, 0x04, 0x00, 0x41, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("heap.wasm", module, sizeof(module), NULL);

	/* It is aborted, and nothing happens to the others, which can be in the same process */

	for (int i = 0; i < 2; i++) {
		int status = 0;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
		TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_ABORT, OCRE_WTERMSIG(status));
	}

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

#ifndef __ZEPHYR__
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

	/* The source always exists on the host, but the destination does not */

	const struct ocre_container_args args = {.mounts = (const char *[]){"/:/ocre-test-mount", NULL}};

	struct ocre_container *container = create_from_bytes("mount.wasm", module, sizeof(module), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(strlen("/ocre-test-mount"), OCRE_WEXITSTATUS(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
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

	struct ocre_container *container = create_from_bytes("loop.wasm", module, sizeof(module), NULL);

	for (int i = 0; i < 100; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));

		/* Do not use ocre_container_wait(), because it would block forever if the kill was lost */

		for (int j = 0; j < 500 && ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING; j++) {
			usleep(10000);
		}

		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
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

	struct ocre_container *container = create_from_bytes("recursion.wasm", module, sizeof(module), NULL);

	/* It is aborted, and the others, which can be in the same process, are not affected */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(blinky));

	for (int i = 0; i < 3; i++) {
		int status = 0;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_NOT_EQUAL_INT(0, status);
	}

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(blinky));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(hello_world));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(hello_world, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_resolve_name(void)
{
	/* This is what needs the largest stack in the host. The exit code is zero if there is at least one address:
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

	struct ocre_container *container = create_from_bytes("resolve.wasm", module, sizeof(module), &args);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}
#endif

#if !defined(__ZEPHYR__) || defined(CONFIG_OCRE_TIMER)
void test_ocre_container_api_without_capability(void)
{
	struct ocre_container *container = create_from_bytes("api.wasm", api_wasm, sizeof(api_wasm), NULL);

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}
#endif

#if !defined(__ZEPHYR__) || defined(CONFIG_OCRE_NETWORKING)
void test_ocre_container_listen(void)
{
	const struct {
		const char **capabilities;
		int exit_code;
	} cases[] = {
#ifdef __ZEPHYR__
		/* A socket that is not bound can never listen there: __WASI_EINVAL */
		{NULL, 28},
		{(const char *[]){"filesystem", NULL}, 28},
		{(const char *[]){"networking", NULL}, 28},
#else
		{NULL, 2}, /* __WASI_EACCES */
		{(const char *[]){"filesystem", NULL}, 2},
		{(const char *[]){"networking", NULL}, 0},
#endif
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_container_args args = {.capabilities = cases[i].capabilities};

		created_images[0][0] = '\0'; /* It is always the same image */

		struct ocre_container *container =
			create_from_bytes("listen.wasm", listen_wasm, sizeof(listen_wasm), &args);
		int status = -1;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(cases[i].exit_code, 0), status);

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	}
}
#endif

#ifndef OCRE_TEST_NO_OCRE_API
void test_ocre_container_publish_out_of_bounds(void)
{
	/* The payload starts 16 bytes before the end of the memory of the container, but it is larger:
	 *
	 * (module
	 *   (import "env" "ocre_subscribe_message" (func (param i32) (result i32)))
	 *   (import "env" "ocre_publish_message" (func (param i32 i32 i32 i32) (result i32)))
	 *   (memory (export "memory") 1)
	 *   (func (export "main") (result i32)
	 *     (drop (call 0 (i32.const 16)))
	 *     (call 1
	 *       (i32.const 16)
	 *       (i32.const 16)
	 *       (i32.sub (i32.shl (memory.size) (i32.const 16)) (i32.const 16))
	 *       (i32.const 4096)))
	 *   (data (i32.const 16) "t\00"))
	 */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x12, 0x03, 0x60, 0x01, 0x7f, 0x01, 0x7f, 0x60,
		0x04, 0x7f, 0x7f, 0x7f, 0x7f, 0x01, 0x7f, 0x60, 0x00, 0x01, 0x7f, 0x02, 0x39, 0x02, 0x03, 0x65, 0x6e,
		0x76, 0x16, 0x6f, 0x63, 0x72, 0x65, 0x5f, 0x73, 0x75, 0x62, 0x73, 0x63, 0x72, 0x69, 0x62, 0x65, 0x5f,
		0x6d, 0x65, 0x73, 0x73, 0x61, 0x67, 0x65, 0x00, 0x00, 0x03, 0x65, 0x6e, 0x76, 0x14, 0x6f, 0x63, 0x72,
		0x65, 0x5f, 0x70, 0x75, 0x62, 0x6c, 0x69, 0x73, 0x68, 0x5f, 0x6d, 0x65, 0x73, 0x73, 0x61, 0x67, 0x65,
		0x00, 0x01, 0x03, 0x02, 0x01, 0x02, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x02, 0x06, 0x6d, 0x65,
		0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00, 0x04, 0x6d, 0x61, 0x69, 0x6e, 0x00, 0x02, 0x0a, 0x1a, 0x01, 0x18,
		0x00, 0x41, 0x10, 0x10, 0x00, 0x1a, 0x41, 0x10, 0x41, 0x10, 0x3f, 0x00, 0x41, 0x10, 0x74, 0x41, 0x10,
		0x6b, 0x41, 0x80, 0x20, 0x10, 0x01, 0x0b, 0x0b, 0x08, 0x01, 0x00, 0x41, 0x10, 0x0b, 0x02, 0x74, 0x00,
	};

	const struct ocre_container_args args = {.capabilities = (const char *[]){"ocre:api", NULL}};

	struct ocre_container *container = create_from_bytes("publish.wasm", module, sizeof(module), &args);

	/* It should be aborted, without blocking the messaging for itself or for the next containers */

	for (int i = 0; i < 2; i++) {
		int status = 0;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
		TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
		TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_ABORT, OCRE_WTERMSIG(status));
	}
}
#endif

void test_ocre_container_trap(void)
{
	/* (module (memory (export "memory") 1) (func (export "_start") unreachable)) */

	static const uint8_t module[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02, 0x01,
		0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',  'e',	'm',  'o',  'r',  'y',	0x02,
		0x00, 0x06, '_',  's',	't',  'a',  'r',  't',	0x00, 0x00, 0x0a, 0x05, 0x01, 0x03, 0x00, 0x00, 0x0b,
	};

	struct ocre_container *container = create_from_bytes("trap.wasm", module, sizeof(module), NULL);

	int status = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_ABORT, OCRE_WTERMSIG(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_not_executed(void)
{
	/* The runtime prepares the container after it is started, so the start succeeds */

	const struct ocre_container_args args = {.mounts = (const char *[]){"/does/not/exist:/mnt", NULL}};

	struct ocre_container *container =
		ocre_context_create_container(context, "hello-world.wasm", NULL, NULL, true, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	int status = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_EXIT_CODE_NOT_EXECUTED, OCRE_WEXITSTATUS(status));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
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
	RUN_TEST(test_ocre_container_get_image_blinky);
	RUN_TEST(test_ocre_container_get_id_null);
	RUN_TEST(test_ocre_container_get_id_hello);
	RUN_TEST(test_ocre_container_pause_unpause_null);
	RUN_TEST(test_ocre_container_pause_unpause_wamr);
	RUN_TEST(test_ocre_container_stop_null);
	RUN_TEST(test_ocre_container_stop_wamr);
	RUN_TEST(test_ocre_container_main_without_start);
	RUN_TEST(test_ocre_container_main_without_result);
	RUN_TEST(test_ocre_container_filesystem_twice);
	RUN_TEST(test_ocre_container_files_in_mount);
	RUN_TEST(test_ocre_container_files_in_mount_and_filesystem);
	RUN_TEST(test_ocre_container_volume);
	RUN_TEST(test_ocre_container_filesystem_isolated);
	RUN_TEST(test_ocre_container_stays_in_its_directory);
	RUN_TEST(test_ocre_container_corrupted_heap);
	RUN_TEST(test_ocre_container_not_executed);
#ifndef __ZEPHYR__
	RUN_TEST(test_ocre_container_mount);
	RUN_TEST(test_ocre_container_kill_right_after_start);
	RUN_TEST(test_ocre_container_recursion);
	RUN_TEST(test_ocre_container_resolve_name);
	RUN_TEST(test_ocre_container_closed_connection);
#endif
#if !defined(__ZEPHYR__) || defined(CONFIG_OCRE_TIMER)
	RUN_TEST(test_ocre_container_api_without_capability);
#endif
#if !defined(__ZEPHYR__) || defined(CONFIG_OCRE_NETWORKING)
	RUN_TEST(test_ocre_container_listen);
	RUN_TEST(test_ocre_container_sockets_are_not_files);
#endif
#ifndef OCRE_TEST_NO_OCRE_API
	RUN_TEST(test_ocre_container_publish_out_of_bounds);
#endif
	RUN_TEST(test_ocre_container_trap);
	RUN_TEST(test_open_files_at_the_same_time);
	return UNITY_END();
}
