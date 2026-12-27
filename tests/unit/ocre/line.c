/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The line that the user types for attach, in a shell of Zephyr or in a terminal of NuttX */

#include <string.h>

#include <unity.h>

#include "util/line.h"

static struct ocre_line line;

void setUp(void)
{
	line = (struct ocre_line){0};
}

void tearDown(void)
{
}

/* Type something, and check what is shown. Returns true if the line is complete. */
static bool type(const char *input, size_t len, const char *expected_echo)
{
	bool complete = false;
	char all[256] = "";

	for (size_t i = 0; i < len; i++) {
		char echo[OCRE_LINE_ECHO_MAX];
		size_t echo_len;

		TEST_ASSERT_FALSE(complete);
		complete = ocre_util_line_type(&line, input[i], echo, &echo_len);
		TEST_ASSERT_LESS_OR_EQUAL_size_t(OCRE_LINE_ECHO_MAX, echo_len);
		strncat(all, echo, echo_len);
	}

	TEST_ASSERT_EQUAL_STRING(expected_echo, all);

	return complete;
}

static void assert_line(const char *expected)
{
	TEST_ASSERT_EQUAL_size_t(strlen(expected), line.len);
	TEST_ASSERT_EQUAL_MEMORY(expected, line.text, line.len);
	line.len = 0;
}

static void test_line(void)
{
	TEST_ASSERT_FALSE(type("ab c", 4, "ab c"));
	TEST_ASSERT_TRUE(type("\r", 1, "\n"));
	assert_line("ab c\n");
	TEST_ASSERT_TRUE(type("\r", 1, "\n"));
	assert_line("\n");
}

/* What the Enter key sends depends on the terminal */
static void test_enter(void)
{
	TEST_ASSERT_TRUE(type("a\r", 2, "a\n"));
	assert_line("a\n");
	TEST_ASSERT_TRUE(type("\nb\r", 3, "b\n"));
	assert_line("b\n");
	TEST_ASSERT_TRUE(type("\0c\n", 3, "c\n"));
	assert_line("c\n");
	TEST_ASSERT_TRUE(type("\n", 1, "\n"));
	assert_line("\n");
}

/* As the terminals of Linux: it sends what is there, and without anything this is the end of the input */
static void test_ctrl_d(void)
{
	TEST_ASSERT_TRUE(type("ab\x04", 3, "ab"));
	assert_line("ab");
	TEST_ASSERT_TRUE(type("\x04", 1, ""));
	TEST_ASSERT_EQUAL_size_t(0, line.len);
	TEST_ASSERT_TRUE(type("a\x7f\x04", 3, "a\b \b"));
	TEST_ASSERT_EQUAL_size_t(0, line.len);
}

static void test_delete(void)
{
	TEST_ASSERT_FALSE(type("\x7f\b", 2, ""));
	TEST_ASSERT_FALSE(type("ab\x7f"
			       "c\b\b",
			       6,
			       "ab\b \b"
			       "c\b \b\b \b"));
	TEST_ASSERT_EQUAL_size_t(0, line.len);

	/* This is a single character */

	TEST_ASSERT_TRUE(type("x\xc3\xa9\x7f\r", 5, "x\xc3\xa9\b \b\n"));
	assert_line("x\n");
}

static void test_control_characters(void)
{
	/* The container gets them, but they do not change the terminal */

	TEST_ASSERT_TRUE(type("a\x1b[A\r", 5, "a[A\n"));
	assert_line("a\x1b[A\n");
}

static void test_long_line(void)
{
	char input[OCRE_LINE_MAX + 10];

	memset(input, 'x', sizeof(input));

	for (size_t i = 0; i < sizeof(input); i++) {
		type(&input[i], 1, i < OCRE_LINE_MAX - 1 ? "x" : "");
	}

	TEST_ASSERT_TRUE(type("\r", 1, "\n"));
	TEST_ASSERT_EQUAL_size_t(OCRE_LINE_MAX, line.len);
	TEST_ASSERT_EQUAL_CHAR('\n', line.text[line.len - 1]);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_line);
	RUN_TEST(test_enter);
	RUN_TEST(test_ctrl_d);
	RUN_TEST(test_delete);
	RUN_TEST(test_control_characters);
	RUN_TEST(test_long_line);
	return UNITY_END();
}
