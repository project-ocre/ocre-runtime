/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The reason of a failure. Check ocre/error.h. */

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include <ocre/error.h>

#include "fail_alloc.h"

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
}

static void test_set_and_clear(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_EXISTS, "%s %d", "text", 7);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_EXISTS, e.code);
	TEST_ASSERT_EQUAL_STRING("text 7", e.text);

	for (int i = 0; i < 2; i++) {
		ocre_error_clear(&e);
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, e.code);
		TEST_ASSERT_NULL(e.text);
	}

	/* It can be used again */

	ocre_error_set(&e, OCRE_ERROR_FAILED, "again");
	TEST_ASSERT_EQUAL_STRING("again", e.text);
	ocre_error_clear(&e);
}

static void test_null(void)
{
	ocre_error_set(NULL, OCRE_ERROR_FAILED, "Nobody wants %s", "it");
	ocre_error_clear(NULL);
}

/* The function that finds the problem knows the most about it */
static void test_first_reason(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "first");
	ocre_error_set(&e, OCRE_ERROR_FAILED, "second");
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, e.code);
	TEST_ASSERT_EQUAL_STRING("first", e.text);
	ocre_error_clear(&e);
}

/* There is always an error after a failure, whatever a runtime engine or a driver gives us */
static void test_invalid_code(void)
{
	const int codes[] = {OCRE_ERROR_NONE, -1, INT_MIN, OCRE_ERROR_FAILED + 1, INT_MAX};
	struct ocre_error e = {0};

	for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		ocre_error_set(&e, codes[i], "first");
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, e.code);
		TEST_ASSERT_EQUAL_STRING("first", e.text);

		/* It counts as the first reason, so nothing is lost */

		ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "second");
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, e.code);
		TEST_ASSERT_EQUAL_STRING("first", e.text);
		ocre_error_clear(&e);
	}
}

static void test_long_text(void)
{
	const size_t len = 1000000;
	struct ocre_error e = {0};
	char *text = malloc(len + 1);

	TEST_ASSERT_NOT_NULL(text);
	memset(text, 'a', len);
	text[len] = '\0';

	ocre_error_set(&e, OCRE_ERROR_FAILED, "%s", text);
	TEST_ASSERT_EQUAL_size_t(len, strlen(e.text));
	ocre_error_clear(&e);
	free(text);
}

/* It is one line, and a name cannot change the terminal of the user */
static void test_control_characters(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_FAILED, "a\nb\x1b[31m\x7f\t\xc3\xa9");
	TEST_ASSERT_EQUAL_STRING("a?b?[31m??\xc3\xa9", e.text);
	ocre_error_clear(&e);
}

static void test_without_memory(void)
{
	struct ocre_error e = {0};

	for (int i = 0; i < 2; i++) {
		fail_alloc_start(1);
		ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "text");
		TEST_ASSERT_TRUE(fail_alloc_stop());
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, e.code);
		TEST_ASSERT_EQUAL_STRING("Not enough memory", e.text);

		/* Another one does not free it */

		ocre_error_set(&e, OCRE_ERROR_FAILED, "other");
		TEST_ASSERT_EQUAL_STRING("Not enough memory", e.text);

		ocre_error_clear(&e);
		ocre_error_clear(&e);
		TEST_ASSERT_NULL(e.text);
	}

	fail_alloc_start(1);
	ocre_error_set(NULL, OCRE_ERROR_FAILED, "text");
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_set_and_clear);
	RUN_TEST(test_null);
	RUN_TEST(test_first_reason);
	RUN_TEST(test_invalid_code);
	RUN_TEST(test_long_text);
	RUN_TEST(test_control_characters);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
