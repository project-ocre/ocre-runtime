/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <poll.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef __ZEPHYR__
#include <pty.h>
#endif

#include <unity.h>
#include <ocre/ocre.h>

#include "apps/environ_wasm.h"
#include "apps/image.h"

#ifndef __ZEPHYR__
#include "apps/isatty_wasm.h"
#endif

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
	 * leave no room in it. The container blocks, because we do not read anything. */

	while (send(stdout_pair[1], arg, sizeof(arg), MSG_DONTWAIT) > 0) {
	}
	while (send(stdout_pair[1], arg, 1, MSG_DONTWAIT) > 0) {
	}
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

#ifndef __ZEPHYR__
/* Run a container that tells which of its standard streams are terminals, as a mask of file descriptors. This does not
 * assert, because it is also used while the standard streams of the test are replaced. A detached container would not
 * use the ones of this process.
 */
static int run_isatty(int stdin_fd, int stdout_fd, int stderr_fd)
{
	int status = -1;

	struct ocre_container *container = ocre_context_create_container(
		context, "isatty.wasm", "wamr/wasip1", NULL, false, false, NULL, stdin_fd, stdout_fd, stderr_fd);

	if (!container || ocre_container_start(container) || ocre_container_wait(container, &status) ||
	    ocre_context_remove_container(context, container)) {
		return -1;
	}

	return OCRE_WIFEXITED(status) ? OCRE_WEXITSTATUS(status) : -1;
}

/* The C library of the container writes each line immediately only if it is to a terminal */
void test_ocre_container_terminal(void)
{
	int terminal[2];
	int pipe_fds[2];

	TEST_ASSERT_EQUAL_INT(0, openpty(&terminal[0], &terminal[1], NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, pipe(pipe_fds));

	write_image(context, "isatty.wasm", isatty_wasm, sizeof(isatty_wasm));

	TEST_ASSERT_EQUAL_HEX(0x7, run_isatty(terminal[1], terminal[1], terminal[1]));
	TEST_ASSERT_EQUAL_HEX(0x0, run_isatty(pipe_fds[0], pipe_fds[1], pipe_fds[1]));

	/* Each one is independent */

	TEST_ASSERT_EQUAL_HEX(0x1, run_isatty(terminal[1], pipe_fds[1], pipe_fds[1]));
	TEST_ASSERT_EQUAL_HEX(0x2, run_isatty(pipe_fds[0], terminal[1], pipe_fds[1]));
	TEST_ASSERT_EQUAL_HEX(0x4, run_isatty(pipe_fds[0], pipe_fds[1], terminal[1]));

	remove_image(context, "isatty.wasm");

	close_pair(terminal);
	close_pair(pipe_fds);
}

/* WAMR handles the file descriptors 0, 1 and 2 in a different way. Run the container with the ones of this process,
 * after replacing them.
 */
static int run_isatty_own(int new_fd)
{
	int saved[3];

	write_image(context, "isatty.wasm", isatty_wasm, sizeof(isatty_wasm));

	fflush(stdout);
	fflush(stderr);

	for (int fd = 0; fd < 3; fd++) {
		saved[fd] = dup(fd);
		TEST_ASSERT_GREATER_THAN_INT(2, saved[fd]);
	}

	for (int fd = 0; fd < 3; fd++) {
		dup2(new_fd, fd);
	}

	int result = run_isatty(STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);

	fflush(stdout);
	fflush(stderr);

	for (int fd = 0; fd < 3; fd++) {
		dup2(saved[fd], fd);
		close(saved[fd]);
	}

	remove_image(context, "isatty.wasm");

	return result;
}

void test_ocre_container_own_terminal(void)
{
	int terminal[2];

	TEST_ASSERT_EQUAL_INT(0, openpty(&terminal[0], &terminal[1], NULL, NULL, NULL));

	/* Nobody reads what is logged there, so it must not block */

	TEST_ASSERT_EQUAL_INT(0, fcntl(terminal[1], F_SETFL, O_RDWR | O_NONBLOCK));

	TEST_ASSERT_EQUAL_HEX(0x7, run_isatty_own(terminal[1]));

	close_pair(terminal);
}

/* It is a character device, like a terminal */
void test_ocre_container_own_null(void)
{
	int null_fd = open("/dev/null", O_RDWR);

	TEST_ASSERT_GREATER_THAN_INT(2, null_fd);

	TEST_ASSERT_EQUAL_HEX(0x0, run_isatty_own(null_fd));

	close(null_fd);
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
	RUN_TEST(test_ocre_container_timer_events);
#endif
	RUN_TEST(test_ocre_container_environment);
	RUN_TEST(test_ocre_container_invalid_image);
#ifndef __ZEPHYR__
	RUN_TEST(test_ocre_container_terminal);
	RUN_TEST(test_ocre_container_own_terminal);
	RUN_TEST(test_ocre_container_own_null);
#endif
	return UNITY_END();
}
