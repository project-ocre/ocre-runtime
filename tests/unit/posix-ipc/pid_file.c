/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* PID file, as defined in pid_file.h */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include "../../../src/programs/daemon/ocred/pid_file.h"

#include "files.h"

static char path[256];

void setUp(void)
{
	tmp_dir_create();
	strcpy(path, tmp_path("test.pid"));
}

void tearDown(void)
{
	ocred_pid_file_release();
	tmp_dir_remove();
}

static void assert_pid(pid_t pid)
{
	char expected[32];
	char contents[64] = "";

	snprintf(expected, sizeof(expected), "%ld\n", (long)pid);

	FILE *f = fopen(path, "r");
	TEST_ASSERT_NOT_NULL(f);
	contents[fread(contents, 1, sizeof(contents) - 1, f)] = '\0';

	/* Closing any descriptor of the file would release a fcntl() lock of this process. So, do it in the end. */

	TEST_ASSERT_EQUAL_STRING(expected, contents);
	fclose(f);
}

/* Try to get the PID file in another process, that ends without releasing it */
static int acquire_in_child(void)
{
	int status;

	fflush(NULL);

	pid_t pid = fork();
	if (pid == 0) {
		_exit(ocred_pid_file_acquire(path) ? 1 : 0);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, pid);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));

	return WEXITSTATUS(status);
}

static void test_acquire_and_release(void)
{
	int fds = count_open_fds();

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
		assert_pid(getpid());

		ocred_pid_file_release();
		TEST_ASSERT_FALSE(tmp_exists("test.pid"));
		TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	}
}

static void test_in_use_by_another_process(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
	TEST_ASSERT_EQUAL_INT(1, acquire_in_child());

	/* The other process does not change it */

	assert_pid(getpid());
}

static void test_available_after_release(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
	ocred_pid_file_release();
	TEST_ASSERT_EQUAL_INT(0, acquire_in_child());
}

/* If the other process crashed, the file is still there, but it is not locked */
static void test_left_by_another_process(void)
{
	TEST_ASSERT_EQUAL_INT(0, acquire_in_child());
	TEST_ASSERT_TRUE(tmp_exists("test.pid"));

	TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
	assert_pid(getpid());
}

static void test_replaces_the_contents(void)
{
	static const char contents[] = "something that is much longer than a PID\n";

	tmp_write("test.pid", contents, strlen(contents));
	TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
	assert_pid(getpid());
}

static void test_invalid_path_fails(void)
{
	int fds = count_open_fds();

	TEST_ASSERT_NOT_EQUAL(0, ocred_pid_file_acquire(tmp_path("missing/test.pid")));
	TEST_ASSERT_NOT_EQUAL(0, ocred_pid_file_acquire(tmp_dir));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_release_without_acquire(void)
{
	tmp_write("test.pid", "1\n", 2);
	ocred_pid_file_release();
	TEST_ASSERT_TRUE(tmp_exists("test.pid"));

	TEST_ASSERT_EQUAL_INT(0, ocred_pid_file_acquire(path));
	ocred_pid_file_release();
	ocred_pid_file_release();
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_acquire_and_release);
	RUN_TEST(test_in_use_by_another_process);
	RUN_TEST(test_available_after_release);
	RUN_TEST(test_left_by_another_process);
	RUN_TEST(test_replaces_the_contents);
	RUN_TEST(test_invalid_path_fails);
	RUN_TEST(test_release_without_acquire);
	return UNITY_END();
}
