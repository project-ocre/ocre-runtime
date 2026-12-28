/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Programs that use the Ocre Library one after the other. On NuttX, they have the same variables. */

#include <sched.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>
#include <ocre/platform/peer.h>

#define TIMEOUT_SECONDS 10

/* Where a program failed. It cannot use the assertions, because they return to the program that runs the tests. */
static volatile int failed_line;

#define CHECK(condition)                                                                                               \
	do {                                                                                                           \
		if (!(condition)) {                                                                                    \
			failed_line = __LINE__;                                                                        \
			return 1;                                                                                      \
		}                                                                                                      \
	} while (0)

void setUp(void)
{
}

void tearDown(void)
{
}

/* Kill a container that waits for its input */
static int kill_program(int argc, char *argv[])
{
	int in[2];
	int out[2];
	int status = 0;
	char c = 'x';

	(void)argc;
	(void)argv;

	CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, in));
	CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, out));
	CHECK(!ocre_initialize(NULL));

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	CHECK(context);

	struct ocre_container *container = ocre_context_create_container(
		context, "cat.wasm", NULL, true,
		&(const struct ocre_container_args){.stdin_fd = in[1], .stdout_fd = out[1]}, NULL);
	CHECK(container);
	CHECK(!ocre_container_start(container, NULL));

	/* After we get this back, it only waits for more */

	CHECK(write(in[0], &c, 1) == 1);
	CHECK(read(out[0], &c, 1) == 1);
	usleep(100 * 1000);

	CHECK(!ocre_container_kill(container, NULL));
	CHECK(!ocre_container_wait(container, &status, -1, NULL));
	CHECK(OCRE_WIFSIGNALED(status));
	CHECK(!ocre_destroy_context(context));
	ocre_deinitialize();

	return 0;
}

static void run_program(const char *name, main_t program)
{
	int status = -1;

	failed_line = 0;

	pid_t pid = task_create(name, SCHED_PRIORITY_DEFAULT, CONFIG_INIT_STACKSIZE, program, NULL);
	TEST_ASSERT_GREATER_THAN_INT(0, pid);

	/* A program that hangs has to make the test fail */

	for (int i = 0; i < TIMEOUT_SECONDS * 100 && waitpid(pid, &status, WNOHANG) != pid; i++) {
		usleep(10000);
	}

	if (status == -1) {
		task_delete(pid);
		TEST_FAIL_MESSAGE("The program did not exit");
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, failed_line, "Failed at this line");
	TEST_ASSERT_TRUE(WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(0, WEXITSTATUS(status));
}

void test_kill_in_each_program(void)
{
	run_program("first", kill_program);
	run_program("second", kill_program);
	run_program("third", kill_program);
}

/* NuttX has no users here, so a message cannot tell which one could connect to ocred */
void test_nobody_else_has_access(void)
{
	TEST_ASSERT_NULL(ocre_platform_explain_access("/tmp/socket"));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_kill_in_each_program);
	RUN_TEST(test_nobody_else_has_access);
	return UNITY_END();
}
