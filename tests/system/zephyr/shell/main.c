/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The "ocre" command of the firmware. It has to answer in the shell where it was typed, and not in the console. */

#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_dummy.h>

#include <unity.h>

#include <ocre/ocre.h>

struct ocre_context *ocre_global_context;

static const struct shell *sh;

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	ocre_global_context = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(ocre_global_context);

	sh = shell_backend_dummy_get_ptr();

	/* It starts in its own thread, and does not print anything before that */

	while (!shell_ready(sh)) {
		k_msleep(1);
	}

	shell_backend_dummy_clear_output(sh);
}

void tearDown(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(ocre_global_context));
	ocre_deinitialize();
}

/* Returns what the command wrote to its shell. It is valid until the next command. */
static const char *run(const char *command, int expected_rc)
{
	size_t size;

	shell_backend_dummy_clear_output(sh);

	int rc = shell_execute_cmd(sh, command);
	const char *output = shell_backend_dummy_get_output(sh, &size);

	TEST_ASSERT_EQUAL_INT_MESSAGE(expected_rc, rc, output);

	return output;
}

static void assert_contains(const char *expected, const char *output)
{
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, expected), output);
}

static void test_result(void)
{
	assert_contains("Ocre version:", run("ocre version", 0));
	assert_contains("print_args.wasm", run("ocre image ls", 0));
	assert_contains("ID\tSTATUS\tIMAGE", run("ocre ps", 0));
}

static void test_errors(void)
{
	assert_contains("Usage: ocre", run("ocre", -1));
	assert_contains("Invalid command: 'ocre nothing'", run("ocre nothing", -1));
	assert_contains("Failed to get container 'nothing'", run("ocre kill nothing", -1));
	assert_contains("Missing URL path", run("ocre pull nothing/image.wasm", -1));
}

/* Longer than the buffers in the way */
static void test_long_message(void)
{
	char command[256];
	char name[201];

	memset(name, 'x', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';
	snprintf(command, sizeof(command), "ocre kill %s", name);

	assert_contains(name, run(command, -1));
}

/* The options have to work in each command, not only in the first one */
static void test_container(void)
{
	for (int i = 0; i < 2; i++) {
		assert_contains("id", run("ocre run -d -n id print_args.wasm one", 0));
		assert_contains("0", run("ocre wait id", 0));
		assert_contains("id\tSTOPPED\tprint_args.wasm", run("ocre ps", 0));
		assert_contains("argv[1]=one\r\n", run("ocre logs id", 0));
		assert_contains("argv[1]=one\r\n", run("ocre logs -f id", 0));
		assert_contains("id", run("ocre rm id", 0));
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_result);
	RUN_TEST(test_errors);
	RUN_TEST(test_long_message);
	RUN_TEST(test_container);
	return UNITY_END();
}
