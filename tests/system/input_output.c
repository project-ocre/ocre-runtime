/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

/* The thread sanitizer does not support the threads that the system creates for the timers of the Ocre API */
#ifdef __has_feature
#if __has_feature(thread_sanitizer)
#define OCRE_TEST_THREAD_SANITIZER 1
#endif
#endif

#include "apps/environ_wasm.h"
#include "apps/image.h"

#define ARG_TEST_STRING "Zirigdum!"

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

static void close_pair(int pair[2])
{
	TEST_ASSERT_EQUAL_INT(0, close(pair[0]));
	TEST_ASSERT_EQUAL_INT(0, close(pair[1]));
}

void test_ocre_container_output_stdout(void)
{
	const struct ocre_container_args args = {
		.argv =
			(const char *[]){
				ARG_TEST_STRING,
				NULL,
			},
	};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	int status = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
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

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close_pair(stdout_pair);
}

void test_ocre_container_large_output(void)
{
	/* This does not fit in the buffer of the socket pair on Zephyr, so the container has to write it in pieces */

	char arg[301];
	memset(arg, 'x', sizeof(arg) - 1);
	arg[sizeof(arg) - 1] = '\0';

	const struct ocre_container_args args = {.argv = (const char *[]){arg, "end", NULL}};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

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

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close(stdout_pair[0]);
	close(stdout_pair[1]);
}

void test_ocre_container_input_stdin_output_stdout(void)
{
	int stdin_pair[2];
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "cat.wasm", "wamr/wasip1", NULL, true, false, NULL,
					      stdin_pair[1], stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	char buf[1000];
	memset(buf, 0, sizeof(buf));

	const size_t len = strlen(ARG_TEST_STRING "\n");
	TEST_ASSERT_EQUAL_INT(len, write(stdin_pair[0], ARG_TEST_STRING "\n", len));

	read_exactly(stdout_pair[0], buf, len);

	TEST_ASSERT_EQUAL_STRING(ARG_TEST_STRING "\n", buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close_pair(stdin_pair);
	close_pair(stdout_pair);
}

void test_ocre_container_input_stdin_output_stderr(void)
{
	const struct ocre_container_args args = {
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

	struct ocre_container *container =
		ocre_context_create_container(context, "cat.wasm", "wamr/wasip1", NULL, true, false, &args,
					      stdin_pair[1], STDOUT_FILENO, stderr_pair[1]);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	char buf[1000];
	memset(buf, 0, sizeof(buf));

	const size_t len = strlen(ARG_TEST_STRING "\n");
	TEST_ASSERT_EQUAL_INT(len, write(stdin_pair[0], ARG_TEST_STRING "\n", len));

	read_exactly(stderr_pair[0], buf, len);

	TEST_ASSERT_EQUAL_STRING(ARG_TEST_STRING "\n", buf);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close_pair(stdin_pair);
	close_pair(stderr_pair);
}

void test_ocre_container_kill_reading(void)
{
	int stdin_pair[2];
	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdin_pair));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "cat.wasm", "wamr/wasip1", NULL, true, false, NULL,
					      stdin_pair[1], stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* After we get this back, the container only waits for more input */

	char c = 'x';
	TEST_ASSERT_EQUAL_INT(1, write(stdin_pair[0], &c, 1));
	TEST_ASSERT_EQUAL_INT(1, read(stdout_pair[0], &c, 1));
	usleep(100 * 1000);

	/* It must stop even if we keep the other end of its input open */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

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

	const struct ocre_container_args args = {.argv = (const char *[]){arg, NULL}};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

#ifndef __ZEPHYR__
	/* On Zephyr, the output does not fit in the buffer of the socket pair. On other platforms it is larger, so
	 * leave no room in it. The container blocks, because we do not read anything.
	 *
	 * This does not use MSG_DONTWAIT, because the local sockets of NuttX ignore it. */

	TEST_ASSERT_EQUAL_INT(0, fcntl(stdout_pair[1], F_SETFL, O_NONBLOCK));
	while (write(stdout_pair[1], arg, sizeof(arg)) > 0) {
	}
	while (write(stdout_pair[1], arg, 1) > 0) {
	}
	TEST_ASSERT_EQUAL_INT(0, fcntl(stdout_pair[1], F_SETFL, 0));
#endif

	struct ocre_container *container =
		ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

#ifdef __ZEPHYR__
	char c;
	TEST_ASSERT_EQUAL_INT(1, read(stdout_pair[0], &c, 1));
#endif

	usleep(100 * 1000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close(stdout_pair[0]);
	close(stdout_pair[1]);
}

#ifndef OCRE_TEST_NO_OCRE_API
/* setUp() and tearDown() initialize and deinitialize Ocre for each test. This one must not be the first, so that we
 * also check that the timers still work after Ocre is initialized again. */
void test_ocre_container_timer_events(void)
{
	const struct ocre_container_args args = {.capabilities = (const char *[]){"ocre:api", NULL}};

	int stdout_pair[2];
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "blinky.wasm", "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, stdout_pair[1], STDERR_FILENO);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* It prints a line which starts with "blink " each second, from the timer callback */

	char line[128];
	size_t len = 0;
	bool blinked = false;
	struct pollfd pfd = {.fd = stdout_pair[0], .events = POLLIN};

	while (!blinked && poll(&pfd, 1, 5000) == 1 && read(stdout_pair[0], &line[len], 1) == 1) {
		if (line[len] == '\n') {
			blinked = !strncmp(line, "blink ", strlen("blink "));
			len = 0;
		} else if (len < sizeof(line) - 1) {
			len++;
		}
	}

	ocre_container_kill(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	close(stdout_pair[0]);
	close(stdout_pair[1]);

	TEST_ASSERT_TRUE(blinked);
}
#endif

void test_ocre_container_environment(void)
{
	static const char expected[] = "A=1\0EMPTY=\0WITH_SPACE=a = b";
	const struct ocre_container_args args = {
		.envp = (const char *[]){"A=1", "EMPTY=", "WITH_SPACE=a = b", NULL},
	};
	char output[sizeof(expected)];
	int stdout_pair[2];
	int status = -1;

	write_image(context, "environ.wasm", environ_wasm, sizeof(environ_wasm));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));

	struct ocre_container *container =
		ocre_context_create_container(context, "environ.wasm", "wamr/wasip1", NULL, true, false, &args,
					      STDIN_FILENO, stdout_pair[1], STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_EQUAL_INT(0, status);

	read_exactly(stdout_pair[0], output, sizeof(output));
	TEST_ASSERT_EQUAL_MEMORY(expected, output, sizeof(expected));

	/* There is nothing else, not even the variables of Ocre itself */

	struct pollfd pfd = {.fd = stdout_pair[0], .events = POLLIN};
	TEST_ASSERT_EQUAL_INT(0, poll(&pfd, 1, 0));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	remove_image(context, "environ.wasm");
	close_pair(stdout_pair);
}

void test_ocre_container_invalid_image(void)
{
	static const uint8_t truncated[] = {0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0e};
	static const uint8_t text[] = "This is not WebAssembly";
	static const struct {
		const uint8_t *data;
		size_t size;
	} images[] = {{text, sizeof(text)}, {truncated, sizeof(truncated)}};

	for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
		write_image(context, "invalid.wasm", images[i].data, images[i].size);

		struct ocre_container *container = ocre_context_create_container(context, "invalid.wasm", "wamr/wasip1",
										 "id", true, false, NULL, -1, -1, -1);
		if (container) {
			TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	}

	remove_image(context, "invalid.wasm");

	/* The next one is not affected */

	struct ocre_container *container = ocre_context_create_container(context, "return0.wasm", "wamr/wasip1", "id",
									 true, false, NULL, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
}

#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM
/* Get what the container wrote to one of its streams */
static void get_logs(struct ocre_container *container, bool follow, int stream, char *output, size_t size)
{
	char paths[2][64];
	int fds[2];

	for (int i = 0; i < 2; i++) {
		snprintf(paths[i], sizeof(paths[i]), "%s/logs%d", ocre_context_get_working_directory(context), i + 1);
		fds[i] = open(paths[i], O_RDWR | O_CREAT | O_TRUNC, 0600);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fds[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, follow, -1, fds[0], fds[1]));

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

	struct ocre_container *container = ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1",
									 NULL, true, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	/* It was not started yet */

	get_logs(container, true, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("", output);

	/* The log is only from the last time */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

		/* This returns when the container exits, and has everything */

		get_logs(container, true, 1, output, sizeof(output));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

		char *line = strstr(output, "argv[1]=" ARG_TEST_STRING "\n");
		TEST_ASSERT_NOT_NULL(line);
		TEST_ASSERT_NULL(strstr(line + 1, "argv[1]="));
	}

	/* It is still there, and nothing came from the standard error */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_NOT_NULL(strstr(output, ARG_TEST_STRING));
	get_logs(container, false, 2, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("", output);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_logs_full(void)
{
	char output[1024];
	char arg[301];
	memset(arg, 'x', sizeof(arg) - 1);
	arg[sizeof(arg) - 1] = '\0';

	const struct ocre_container_args args = {.argv = (const char *[]){"first", arg, arg, "last", NULL}};

	struct ocre_container *container = ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1",
									 NULL, true, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	/* The oldest output is not there anymore */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_NULL(strstr(output, "first"));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[4]=last\n"));
	TEST_ASSERT_LESS_THAN_size_t(CONFIG_OCRE_CONTAINER_LOG_SIZE, strlen(output));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_logs_explicit_output(void)
{
	struct ocre_container *container = ocre_context_create_container(
		context, "return0.wasm", "wamr/wasip1", NULL, true, false, NULL, -1, STDOUT_FILENO, STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);

	/* The output goes somewhere else */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_logs(container, false, -1, STDOUT_FILENO, STDERR_FILENO));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
}

void test_ocre_container_foreground(void)
{
	static const char line[] = "argv[1]=" ARG_TEST_STRING "\n";
	const struct ocre_container_args args = {.argv = (const char *[]){ARG_TEST_STRING, NULL}};
	char output[1024];
	int pair[2];
	char c;

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pair));

	struct ocre_container *container = ocre_context_create_container(context, "print_args.wasm", "wamr/wasip1",
									 NULL, false, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, pair[1], pair[1]));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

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

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	close_pair(pair);
}

struct attach_arguments {
	struct ocre_container *container;
	int fd;
	int result;
};

static void *attach(void *arg)
{
	struct attach_arguments *arguments = arg;

	arguments->result =
		ocre_container_attach(arguments->container, arguments->fd, arguments->fd, arguments->fd, NULL);

	return NULL;
}

void test_ocre_container_attach(void)
{
	/* What the user types, and what the container writes */

	static const char expected[] = "hello\nhello\n";
	const struct ocre_container_args args = {.interactive = true};
	char output[256];
	int terminal[2];
	pthread_t user;

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, terminal));
	TEST_ASSERT_EQUAL_INT(0, fcntl(terminal[1], F_SETFL, O_NONBLOCK));

	struct ocre_container *container =
		ocre_context_create_container(context, "cat.wasm", "wamr/wasip1", NULL, true, false, &args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	struct attach_arguments arguments = {.container = container, .fd = terminal[1], .result = -1};
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&user, NULL, attach, &arguments));

	TEST_ASSERT_EQUAL_INT(6, write(terminal[0], "hello\r", 6));
	memset(output, 0, sizeof(output));
	read_exactly(terminal[0], output, strlen(expected));
	TEST_ASSERT_EQUAL_STRING(expected, output);

	/* The user leaves with Ctrl-X and d. The container continues to run. */

	TEST_ASSERT_EQUAL_INT(2, write(terminal[0], "\030d", 2));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(user, NULL));
	TEST_ASSERT_EQUAL_INT(1, arguments.result);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* What the user typed is not in the log */

	get_logs(container, false, 1, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	close_pair(terminal);
}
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
#ifndef OCRE_TEST_NO_OCRE_API
#ifndef OCRE_TEST_THREAD_SANITIZER
	RUN_TEST(test_ocre_container_timer_events);
#endif
#endif
	RUN_TEST(test_ocre_container_environment);
	RUN_TEST(test_ocre_container_invalid_image);
#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM
	RUN_TEST(test_ocre_container_logs);
	RUN_TEST(test_ocre_container_logs_full);
	RUN_TEST(test_ocre_container_logs_explicit_output);
	RUN_TEST(test_ocre_container_foreground);
	RUN_TEST(test_ocre_container_attach);
#endif
	return UNITY_END();
}
