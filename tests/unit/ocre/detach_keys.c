/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The keys to leave a container without stopping it */

#include <string.h>

#include <unity.h>

#include "util/detach_keys.h"

static struct ocre_detach_keys keys;

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_util_detach_keys_parse(&keys, NULL));
}

void tearDown(void)
{
}

/* Type something. Returns true if the user left. */
static bool type(const char *input, const char *expected)
{
	size_t len;
	char output[64];

	bool left = ocre_util_detach_keys_match(&keys, input, strlen(input), output, &len);

	output[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, output);

	return left;
}

static void test_default(void)
{
	TEST_ASSERT_FALSE(type("abc\r", "abc\r"));
	TEST_ASSERT_TRUE(type("ab\x18"
			      "dc",
			      "ab"));

	/* One key at a time, which is how a person types */

	TEST_ASSERT_FALSE(type("\x18", ""));
	TEST_ASSERT_TRUE(type("d", ""));
	TEST_ASSERT_FALSE(type("\x18", ""));
	TEST_ASSERT_TRUE(type("D", ""));
}

/* If it was something else, the container gets all of it */
static void test_other_keys(void)
{
	TEST_ASSERT_FALSE(type("\x18", ""));
	TEST_ASSERT_FALSE(type("e", "\x18"
				    "e"));
	TEST_ASSERT_FALSE(type("d", "d"));
	TEST_ASSERT_FALSE(type("\x18", ""));
	TEST_ASSERT_FALSE(type("\x18", "\x18"));
	TEST_ASSERT_TRUE(type("d", ""));
}

static void test_chosen_keys(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_util_detach_keys_parse(&keys, "ctrl-p,ctrl-q"));
	TEST_ASSERT_FALSE(type("\x18"
			       "d",
			       "\x18"
			       "d"));
	TEST_ASSERT_TRUE(type("\x10\x11", ""));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_detach_keys_parse(&keys, "a,a,b"));
	TEST_ASSERT_TRUE(type("aaab", "a"));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_detach_keys_parse(&keys, "ctrl-]"));
	TEST_ASSERT_TRUE(type("x\x1d", "x"));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_detach_keys_parse(&keys, "1,2,3,4,5,6,7,8"));
	TEST_ASSERT_FALSE(type("1234567", ""));
	TEST_ASSERT_TRUE(type("8", ""));
}

static void test_invalid_keys(void)
{
	static const char *const invalid[] = {"",	  ",",	    "ctrl-", "ctrl-1", "ctrl-x,",	   "ctrl-xd",
					      "ctrl-x d", "ctrl-X", "a, b",  "ab",     "1,2,3,4,5,6,7,8,9"};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(0, ocre_util_detach_keys_parse(&keys, invalid[i]), invalid[i]);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_default);
	RUN_TEST(test_other_keys);
	RUN_TEST(test_chosen_keys);
	RUN_TEST(test_invalid_keys);
	return UNITY_END();
}
