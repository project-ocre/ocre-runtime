/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <pty.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/output.h>

static char dir[] = "/tmp/ocre-output-XXXXXX";

void setUp(void)
{
	strcpy(strrchr(dir, '-'), "-XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(dir));
}

void tearDown(void)
{
	char path[64];

	snprintf(path, sizeof(path), "%s/log", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/log.old", dir);
	unlink(path);
	TEST_ASSERT_EQUAL_INT(0, rmdir(dir));
}

static void write_string(int fd, const char *string)
{
	TEST_ASSERT_EQUAL_INT(strlen(string), write(fd, string, strlen(string)));
}

static void finish(struct ocre_output *output, const int *pipes)
{
	close(pipes[0]);
	close(pipes[1]);
	ocre_output_wait(output);
	ocre_output_free(output);
}

static void assert_read(int fd, const char *expected)
{
	char buffer[256] = {0};

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, read(fd, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING(expected, buffer);
}

static void assert_logs(const char *out, const char *err)
{
	int out_pipe[2];
	int err_pipe[2];

	TEST_ASSERT_EQUAL_INT(0, pipe(out_pipe));
	TEST_ASSERT_EQUAL_INT(0, pipe(err_pipe));
	TEST_ASSERT_EQUAL_INT(0, ocre_output_print(dir, false, out_pipe[1], err_pipe[1], NULL, NULL));
	close(out_pipe[1]);
	close(err_pipe[1]);
	assert_read(out_pipe[0], out);
	assert_read(err_pipe[0], err);
	close(out_pipe[0]);
	close(err_pipe[0]);
}

void test_log_only(void)
{
	int pipes[2];
	const int targets[2] = {OCRE_OUTPUT_LOG_ONLY, OCRE_OUTPUT_LOG_ONLY};

	struct ocre_output *output = ocre_output_start(dir, targets, pipes, -1);
	TEST_ASSERT_NOT_NULL(output);
	TEST_ASSERT_TRUE(isatty(pipes[0]));
	TEST_ASSERT_TRUE(isatty(pipes[1]));

	/* The terminal does not change anything */

	write_string(pipes[0], "one\ntwo\t\r\n\x03\x04");
	write_string(pipes[1], "error\n");
	finish(output, pipes);

	assert_logs("one\ntwo\t\r\n\x03\x04", "error\n");
}

void test_pipe(void)
{
	int target[2];
	int pipes[2];

	TEST_ASSERT_EQUAL_INT(0, pipe(target));

	struct ocre_output *output = ocre_output_start(dir, (const int[2]){target[1], OCRE_OUTPUT_IGNORED}, pipes, -1);
	TEST_ASSERT_NOT_NULL(output);
	TEST_ASSERT_FALSE(isatty(pipes[0]));
	TEST_ASSERT_EQUAL_INT(-1, pipes[1]);

	write_string(pipes[0], "hello\n");
	finish(output, pipes);

	assert_read(target[0], "hello\n");
	assert_logs("hello\n", "");
	close(target[0]);
	close(target[1]);
}

void test_terminal(void)
{
	int master, slave;
	int target[2];
	int pipes[2];

	TEST_ASSERT_EQUAL_INT(0, openpty(&master, &slave, NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, pipe(target));

	/* Each stream is independent */

	struct ocre_output *output = ocre_output_start(dir, (const int[2]){slave, target[1]}, pipes, -1);
	TEST_ASSERT_NOT_NULL(output);
	TEST_ASSERT_TRUE(isatty(pipes[0]));
	TEST_ASSERT_FALSE(isatty(pipes[1]));

	write_string(pipes[0], "hello\n");
	finish(output, pipes);

	/* Only the actual terminal adds the carriage return */

	assert_read(master, "hello\r\n");
	assert_logs("hello\n", "");
	close(master);
	close(slave);
	close(target[0]);
	close(target[1]);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_log_only);
	RUN_TEST(test_pipe);
	RUN_TEST(test_terminal);
	return UNITY_END();
}
