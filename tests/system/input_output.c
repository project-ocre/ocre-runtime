/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __ZEPHYR__
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef OCRE_TEST_CLIENT
#include <termios.h>
#endif

#include <unity.h>
#include <ocre/ocre.h>

#include "apps/cli_wasm.h"
#include "apps/environ_wasm.h"
#include "apps/image.h"
#include "../unit/common/skipped.h"

#define ARG_TEST_STRING "Zirigdum!"

struct ocre_context *context;

void setUp(void)
{
	context = NULL;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
}

void tearDown(void)
{
	int rc = ocre_destroy_context(context);
	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(0, rc);
}

/* A single read() is allowed to return only a part of the output */
static void read_exactly(int fd, char *buf, size_t len)
{
	size_t received = 0;

	while (received < len) {
		ssize_t n = read(fd, buf + received, len - received);
		TEST_ASSERT_GREATER_THAN_INT(0, n);
		received += n;
	}
}

/* Read until there is nothing new for some time. Returns how many bytes arrived. */
static size_t read_for(int fd, char *buf, size_t size, int timeout_ms)
{
	size_t received = 0;
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	while (received < size && poll(&pfd, 1, timeout_ms) > 0) {
		ssize_t n = read(fd, buf + received, size - received);
		if (n <= 0) {
			break;
		}

		received += n;
	}

	return received;
}

static void close_pair(int pair[2])
{
	TEST_ASSERT_EQUAL_INT(0, close(pair[0]));
	TEST_ASSERT_EQUAL_INT(0, close(pair[1]));
}

void test_ocre_container_output_stdout(void)
{
	struct ocre_container_args args = {
		.argv =
			(const char *[]){
				ARG_TEST_STRING,
				NULL,
			},
	};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	args.stdout_fd = stdout_pair[1];

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	/* The first line has the name of the program */

	char c;
	do {
		read_exactly(stdout_pair[0], &c, 1);
	} while (c != '\n');

	char buf[sizeof("argv[1]=" ARG_TEST_STRING "\n")];
	memset(buf, 0, sizeof(buf));

	read_exactly(stdout_pair[0], buf, sizeof(buf) - 1);

	TEST_ASSERT_EQUAL_STRING("argv[1]=" ARG_TEST_STRING "\n", buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close_pair(stdout_pair);
}

void test_ocre_container_large_output(void)
{
	/* This does not fit in the buffer of the socket pair on Zephyr, so the container has to write it in pieces */

	char arg[301];
	memset(arg, 'x', sizeof(arg) - 1);
	arg[sizeof(arg) - 1] = '\0';

	struct ocre_container_args args = {.argv = (const char *[]){arg, "end", NULL}};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	args.stdout_fd = stdout_pair[1];

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* Everything from the second line until the end of the third one */

	char buf[400];
	size_t len = 0;
	int lines = 0;

	while (lines < 3) {
		char c;
		TEST_ASSERT_EQUAL_INT(1, read(stdout_pair[0], &c, 1));

		if (lines > 0) {
			TEST_ASSERT_LESS_THAN_size_t(sizeof(buf) - 1, len);
			buf[len++] = c;
		}

		if (c == '\n') {
			lines++;
		}
	}

	buf[len] = '\0';

	char expected[400];
	snprintf(expected, sizeof(expected), "argv[1]=%s\nargv[2]=end\n", arg);

	TEST_ASSERT_EQUAL_STRING(expected, buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close(stdout_pair[0]);
	close(stdout_pair[1]);
}

void test_ocre_container_input_stdin_output_stdout(void)
{
	int stdin_pair[2];
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", NULL, true,
		&(const struct ocre_container_args){.stdin_fd = stdin_pair[1], .stdout_fd = stdout_pair[1]}, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	char buf[1000];
	memset(buf, 0, sizeof(buf));

	const size_t len = strlen(ARG_TEST_STRING "\n");
	TEST_ASSERT_EQUAL_INT(len, write(stdin_pair[0], ARG_TEST_STRING "\n", len));

	read_exactly(stdout_pair[0], buf, len);

	TEST_ASSERT_EQUAL_STRING(ARG_TEST_STRING "\n", buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close_pair(stdin_pair);
	close_pair(stdout_pair);
}

void test_ocre_container_input_stdin_output_stderr(void)
{
	struct ocre_container_args args = {
		.argv =
			(const char *[]){
				"-e",
				NULL,
			},
	};

	int stdin_pair[2];
	int stderr_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stderr_pair));

	args.stdin_fd = stdin_pair[1];
	args.stderr_fd = stderr_pair[1];

	struct ocre_container *container = ocre_context_create_container(context, "cat", NULL, true, &args, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	char buf[1000];
	memset(buf, 0, sizeof(buf));

	const size_t len = strlen(ARG_TEST_STRING "\n");
	TEST_ASSERT_EQUAL_INT(len, write(stdin_pair[0], ARG_TEST_STRING "\n", len));

	read_exactly(stderr_pair[0], buf, len);

	TEST_ASSERT_EQUAL_STRING(ARG_TEST_STRING "\n", buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close_pair(stdin_pair);
	close_pair(stderr_pair);
}

void test_ocre_container_kill_reading(void)
{
	int stdin_pair[2];
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", NULL, true,
		&(const struct ocre_container_args){.stdin_fd = stdin_pair[1], .stdout_fd = stdout_pair[1]}, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* After we get this back, the container only waits for more input */

	char c = 'x';
	TEST_ASSERT_EQUAL_INT(1, write(stdin_pair[0], &c, 1));
	TEST_ASSERT_EQUAL_INT(1, read(stdout_pair[0], &c, 1));
	usleep(100 * 1000);

	/* It must stop even if we keep the other end of its input open */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close(stdin_pair[0]);
	close(stdin_pair[1]);
	close(stdout_pair[0]);
	close(stdout_pair[1]);
}

void test_ocre_container_kill_writing(void)
{
	char arg[301];
	memset(arg, 'x', sizeof(arg) - 1);
	arg[sizeof(arg) - 1] = '\0';

	struct ocre_container_args args = {.argv = (const char *[]){arg, NULL}};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

#ifndef __ZEPHYR__
	/* On Zephyr, the output does not fit in the buffer of the socket pair. On other platforms it is larger, so
	 * leave no room in it. The container blocks, because we do not read anything. */

	while (send(stdout_pair[1], arg, sizeof(arg), MSG_DONTWAIT) > 0) {
	}
	while (send(stdout_pair[1], arg, 1, MSG_DONTWAIT) > 0) {
	}
#endif

	args.stdout_fd = stdout_pair[1];

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

#ifdef __ZEPHYR__
	char c;
	TEST_ASSERT_EQUAL_INT(1, read(stdout_pair[0], &c, 1));
#endif

	usleep(100 * 1000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close(stdout_pair[0]);
	close(stdout_pair[1]);
}

void test_ocre_container_environment(void)
{
	static const char expected[] = "A=1\0EMPTY=\0WITH_SPACE=a = b";
	struct ocre_container_args args = {
		.envp = (const char *[]){"A=1", "EMPTY=", "WITH_SPACE=a = b", NULL},
	};
	char output[sizeof(expected)];
	int stdout_pair[2];
	int status = -1;

	write_image(context, "environ", environ_wasm, sizeof(environ_wasm));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	args.stdout_fd = stdout_pair[1];

	struct ocre_container *container = ocre_context_create_container(context, "environ", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	read_exactly(stdout_pair[0], output, sizeof(output));
	TEST_ASSERT_EQUAL_MEMORY(expected, output, sizeof(expected));

	/* There is nothing else, not even the variables of Ocre itself */

	struct pollfd pfd = {.fd = stdout_pair[0], .events = POLLIN};
	TEST_ASSERT_EQUAL_INT(0, poll(&pfd, 1, 0));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "environ");
	close_pair(stdout_pair);
}

void test_ocre_container_invalid_image(void)
{
	static const uint8_t truncated[] = {0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0e};
	static const uint8_t text[] = "This is not WebAssembly";

	/* The start of the file already tells that it is something else, so it is not an image */

	TEST_ASSERT_EQUAL_INT(-1, load_program(context, "invalid", text, sizeof(text), NULL));

	/* Only the runtime engine finds out that the rest is missing */

	write_image(context, "invalid", truncated, sizeof(truncated));

	struct ocre_container *invalid = ocre_context_create_container(context, "invalid", "id", true, NULL, NULL);
	if (invalid) {
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(invalid, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, invalid, NULL));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	remove_image(context, "invalid");

	/* The next one is not affected */

	int status = -1;
	struct ocre_container *container = ocre_context_create_container(context, "return0", "id", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* What the user types is for the program that starts the container. Only who attaches to it can give it an input. */
void test_ocre_container_detached_input(void)
{
	char buf[32];
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

#ifndef __ZEPHYR__
	/* The standard input of Zephyr is always at its end, and it is not possible to replace it */

	int stdin_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));

	const int own_input = dup(STDIN_FILENO);
	TEST_ASSERT_EQUAL_INT(STDIN_FILENO, dup2(stdin_pair[1], STDIN_FILENO));
	TEST_ASSERT_EQUAL_INT(6, write(stdin_pair[0], "typed\n", 6));
#endif

	const struct ocre_container_args args = {.stdout_fd = stdout_pair[1]};
	struct ocre_container *container = ocre_context_create_container(context, "cat", NULL, true, &args, NULL);
	const int rc = ocre_container_start(container, NULL);

	/* It ends by itself, because its input is at the end */

	for (int i = 0; i < 100 && ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING; i++) {
		usleep(100000);
	}

	const bool ended = ocre_container_kill(container, NULL) != 0;

#ifndef __ZEPHYR__
	/* Without our own input, it is closed as before */

	if (own_input < 0) {
		close(STDIN_FILENO);
	} else {
		dup2(own_input, STDIN_FILENO);
		close(own_input);
	}
#endif

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(ended);
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL_size_t(0, read_for(stdout_pair[0], buf, sizeof(buf), 100));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

#ifndef __ZEPHYR__
	/* Nobody has taken it */

	read_exactly(stdin_pair[1], buf, 6);
	TEST_ASSERT_EQUAL_MEMORY("typed\n", buf, 6);
	close_pair(stdin_pair);
#endif

	close_pair(stdout_pair);
}

/* The policies are tested with the command line. This is about the runtime engine: it runs the same instance again. */
void test_ocre_container_restart_policy(void)
{
	static const char expected[] = "run\nrun\nrun\n";
	char buf[32] = {0};
	int status = -1;
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	write_image(context, "cli", cli_wasm, sizeof(cli_wasm));

	/* Each run writes a line and fails */

	const struct ocre_container_args args = {
		.argv = (const char *[]){"out", "run", "exit", "1", NULL},
		.restart = "on-failure:2",
		.stdout_fd = stdout_pair[1],
	};
	struct ocre_container *container = ocre_context_create_container(context, "cli", "restart", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* The first run, and two more after 100 and 200 ms. A slow device needs more time. Nothing comes after them:
	 * a fourth run would be 400 ms later.
	 */

	size_t len = read_for(stdout_pair[0], buf, strlen(expected), 10000);
	len += read_for(stdout_pair[0], buf + len, sizeof(buf) - 1 - len, 2000);

	/* With the daemon and daemonless programs, only the first run has our file descriptor, and the next ones write
	 * to the log. The library has no log for a container with its own output, so this fails there.
	 */

	if (!ocre_container_logs(container, false, -1, stdout_pair[1], stdout_pair[1], NULL)) {
		read_for(stdout_pair[0], buf + len, sizeof(buf) - 1 - len, 2000);
	}

	TEST_ASSERT_EQUAL_STRING(expected, buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	remove_image(context, "cli");
	close_pair(stdout_pair);
}

/* The library for Linux has no logs, but the daemon and the daemonless program have them */
#if defined(CONFIG_OCRE_CONTAINER_LOG_IN_RAM) || defined(OCRE_TEST_CLIENT)
/* Get what the container wrote to one of its streams */
static void get_logs(struct ocre_container *container, bool follow, int stream, char *output, size_t size)
{
	char paths[2][256];
	int fds[2];

	for (int i = 0; i < 2; i++) {
		/* Without the end of their names, the two would be the same file */

		TEST_ASSERT_LESS_THAN_INT(sizeof(paths[i]),
					  snprintf(paths[i], sizeof(paths[i]), "%s/logs%d",
						   ocre_context_get_working_directory(context), i + 1));
		fds[i] = open(paths[i], O_RDWR | O_CREAT | O_TRUNC, 0600);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fds[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, follow, -1, fds[0], fds[1], NULL));

	TEST_ASSERT_EQUAL_INT(0, lseek(fds[stream - 1], 0, SEEK_SET));
	ssize_t len = read(fds[stream - 1], output, size - 1);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, len);
	output[len] = '\0';

	for (int i = 0; i < 2; i++) {
		close(fds[i]);
		unlink(paths[i]);
	}
}

void test_ocre_container_logs(void)
{
	char output[1024];
	const struct ocre_container_args args = {.argv = (const char *[]){ARG_TEST_STRING, NULL}};

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* It was not started yet */

	get_logs(container, true, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("", output);

	/* The log is only from the last time */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		/* This returns when the container exits, and has everything */

		get_logs(container, true, 1, output, sizeof(output));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

		char *line = strstr(output, "argv[1]=" ARG_TEST_STRING "\n");
		TEST_ASSERT_NOT_NULL(line);
		TEST_ASSERT_NULL(strstr(line + 1, "argv[1]="));
	}

	/* It is still there, and nothing came from the standard error */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_NOT_NULL(strstr(output, ARG_TEST_STRING));
	get_logs(container, false, 2, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("", output);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM
void test_ocre_container_logs_full(void)
{
	char output[1024];
	char arg[301];
	memset(arg, 'x', sizeof(arg) - 1);
	arg[sizeof(arg) - 1] = '\0';

	const struct ocre_container_args args = {.argv = (const char *[]){"first", arg, arg, "last", NULL}};

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	/* The oldest output is not there anymore */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_NULL(strstr(output, "first"));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[4]=last\n"));
	TEST_ASSERT_LESS_THAN_size_t(CONFIG_OCRE_CONTAINER_LOG_SIZE, strlen(output));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}
#else
SKIPPED_TEST(test_ocre_container_logs_full, "On Linux, a log has 1 MB. The unit test output fills one.")
#endif

void test_ocre_container_logs_explicit_output(void)
{
	const struct ocre_container_args args = {.stdout_fd = STDOUT_FILENO, .stderr_fd = STDERR_FILENO};
	struct ocre_container *container = ocre_context_create_container(context, "return0", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* The output goes somewhere else */

#ifdef OCRE_TEST_CLIENT
	/* There is a log, because this was only for one run. The test for the restart policy has the next ones. */

	char output[16];

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("", output);
#else
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_logs(container, false, -1, STDOUT_FILENO, STDERR_FILENO, NULL));
#endif
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_ocre_container_foreground(void)
{
	static const char line[] = "argv[1]=" ARG_TEST_STRING "\n";
	const struct ocre_container_args args = {.argv = (const char *[]){ARG_TEST_STRING, NULL}};
	char output[1024];
	int pair[2];
	char c;

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, pair[1], pair[1]));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* The first line has the name of the program */

	do {
		read_exactly(pair[0], &c, 1);
	} while (c != '\n');

	memset(output, 0, sizeof(output));
	read_exactly(pair[0], output, strlen(line));
	TEST_ASSERT_EQUAL_STRING(line, output);

	/* The log has the same */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_NOT_NULL(strstr(output, line));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	close_pair(pair);
}

/* With the client library, the server can still be about to start it */
static void wait_until_running(struct ocre_container *container)
{
	for (int i = 0; i < 100 && ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_CREATED; i++) {
		usleep(100000);
	}

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
}

#ifndef OCRE_TEST_DAEMONLESS
/* Somebody does not want to wait for the container anymore, and it goes on */
void test_ocre_container_cancel(void)
{
	char output[1024];
	int cancel[2];
	int input[2];
	int status = -1;

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, cancel));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, input));
	TEST_ASSERT_EQUAL_INT(0, fcntl(cancel[1], F_SETFL, O_NONBLOCK));

	const struct ocre_container_args args = {.stdin_fd = input[1]};
	struct ocre_container *container = ocre_context_create_container(context, "cat", NULL, false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	TEST_ASSERT_EQUAL_INT(1, write(cancel[0], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_start_and_wait(container, &status, cancel[1], NULL));
	wait_until_running(container);
	TEST_ASSERT_EQUAL_INT(1, write(cancel[0], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_wait(container, &status, cancel[1], NULL));
	TEST_ASSERT_EQUAL_INT(1, write(cancel[0], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_logs(container, true, cancel[1], STDOUT_FILENO, STDERR_FILENO, NULL));
	TEST_ASSERT_EQUAL_INT(-1, status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* The library has read what cancelled it, and the client has not */

	read_for(cancel[1], output, sizeof(output), 0);

	/* It still does its work, until the end */

	TEST_ASSERT_EQUAL_INT(6, write(input[0], "hello\n", 6));
	TEST_ASSERT_EQUAL_INT(0, close(input[0]));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, cancel[1], NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, 0), status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(0, close(input[1]));
	close_pair(cancel);
}
#else
SKIPPED_TEST(test_ocre_container_cancel, "In daemonless, a signal ends the program that waits, and nothing else")
#endif

struct attach_arguments {
	struct ocre_container *container;
	int fd;
	int result;
};

static void *attach(void *arg)
{
	struct attach_arguments *arguments = arg;

	arguments->result =
		ocre_container_attach(arguments->container, arguments->fd, arguments->fd, arguments->fd, NULL, NULL);

	return NULL;
}

/* The first one is the end of the user. The library also looks for the keys in other files. With the client, there are
 * only keys in a terminal.
 */
static void open_terminal(int ends[2])
{
#ifdef OCRE_TEST_CLIENT
	struct termios settings;

	ends[0] = posix_openpt(O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, ends[0]);
	TEST_ASSERT_EQUAL_INT(0, grantpt(ends[0]));
	TEST_ASSERT_EQUAL_INT(0, unlockpt(ends[0]));
	ends[1] = open(ptsname(ends[0]), O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, ends[1]);

	/* The ends of the lines are the ones of the container */

	TEST_ASSERT_EQUAL_INT(0, tcgetattr(ends[1], &settings));
	settings.c_oflag &= ~OPOST;
	TEST_ASSERT_EQUAL_INT(0, tcsetattr(ends[1], TCSANOW, &settings));
#else
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, O_NONBLOCK));
#endif
}

static pthread_t start_attach(struct attach_arguments *arguments)
{
	pthread_t user;

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&user, NULL, attach, arguments));

#ifdef OCRE_TEST_CLIENT
	/* Before the client has changed the terminal, Linux does not send keys such as Ctrl-D to it */

	struct termios settings;

	do {
		usleep(1000);
		TEST_ASSERT_EQUAL_INT(0, tcgetattr(arguments->fd, &settings));
	} while (settings.c_lflag & ICANON);
#endif

	return user;
}

/* On Linux, the echo comes from a pseudo terminal, which also sends a carriage return */
static void expect_lines(int fd, const char *expected)
{
	char output[64];
	size_t len = 0;

	TEST_ASSERT_LESS_THAN_size_t(sizeof(output), strlen(expected));

	while (len < strlen(expected)) {
		read_exactly(fd, output + len, 1);
		len += output[len] != '\r';
	}

	output[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, output);
}

void test_ocre_container_attach(void)
{
	/* What the user types, and what the container writes */

	static const char expected[] = "hello\nhello\n";
	const struct ocre_container_args args = {.interactive = true};
	char output[256];
	int terminal[2];

	open_terminal(terminal);

	struct ocre_container *container = ocre_context_create_container(context, "cat", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	struct attach_arguments arguments = {.container = container, .fd = terminal[1], .result = -1};
	pthread_t user = start_attach(&arguments);

	TEST_ASSERT_EQUAL_INT(6, write(terminal[0], "hello\r", 6));
	expect_lines(terminal[0], expected);

	/* The user leaves with Ctrl-X and d. The container continues to run. */

	TEST_ASSERT_EQUAL_INT(2, write(terminal[0], "\030d", 2));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(user, NULL));
	TEST_ASSERT_EQUAL_INT(1, arguments.result);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* What the user typed is not in the log */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	/* With Ctrl-D, the program finds the end of its input. So it ends by itself, and with it the command of the
	 * user. The program already waits for the input here.
	 */

	int status = -1;

	user = start_attach(&arguments);
	TEST_ASSERT_EQUAL_INT(1, write(terminal[0], "\004", 1));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(user, NULL));
	TEST_ASSERT_EQUAL_INT(0, arguments.result);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);

	/* The end was only for this run */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	user = start_attach(&arguments);
	TEST_ASSERT_EQUAL_INT(7, write(terminal[0], "hello\r\004", 7));
	expect_lines(terminal[0], expected);
	TEST_ASSERT_EQUAL_INT(0, pthread_join(user, NULL));
	TEST_ASSERT_EQUAL_INT(0, arguments.result);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	close_pair(terminal);
}
#else
#define NO_LOGS "The library for Linux has no logs, and writes to the files of its caller"

SKIPPED_TEST(test_ocre_container_logs, NO_LOGS)
SKIPPED_TEST(test_ocre_container_logs_full, NO_LOGS)
SKIPPED_TEST(test_ocre_container_logs_explicit_output, NO_LOGS)
SKIPPED_TEST(test_ocre_container_foreground, NO_LOGS)
SKIPPED_TEST(test_ocre_container_cancel, NO_LOGS)
SKIPPED_TEST(test_ocre_container_attach, NO_LOGS)
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_container_output_stdout);
	RUN_TEST(test_ocre_container_large_output);
	RUN_TEST(test_ocre_container_input_stdin_output_stdout);
	RUN_TEST(test_ocre_container_input_stdin_output_stderr);
	RUN_TEST(test_ocre_container_kill_reading);
	RUN_TEST(test_ocre_container_kill_writing);
	RUN_TEST(test_ocre_container_environment);
	RUN_TEST(test_ocre_container_invalid_image);
	RUN_TEST(test_ocre_container_detached_input);
	RUN_TEST(test_ocre_container_restart_policy);
	RUN_TEST(test_ocre_container_logs);
	RUN_TEST(test_ocre_container_logs_full);
	RUN_TEST(test_ocre_container_logs_explicit_output);
	RUN_TEST(test_ocre_container_foreground);
	RUN_TEST(test_ocre_container_cancel);
	RUN_TEST(test_ocre_container_attach);
	return UNITY_END();
}
