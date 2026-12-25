/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <unity.h>

#include "restart.h"

#define LONG_RUN_MS 10000

static struct restart restart;

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_parse(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse(NULL, &restart));
	TEST_ASSERT_EQUAL(RESTART_NO, restart.policy);
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse("no", &restart));
	TEST_ASSERT_EQUAL(RESTART_NO, restart.policy);
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse("always", &restart));
	TEST_ASSERT_EQUAL(RESTART_ALWAYS, restart.policy);
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse("unless-stopped", &restart));
	TEST_ASSERT_EQUAL(RESTART_UNLESS_STOPPED, restart.policy);
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse("on-failure", &restart));
	TEST_ASSERT_EQUAL(RESTART_ON_FAILURE, restart.policy);
	TEST_ASSERT_EQUAL_UINT(0, restart.max_retries);
	TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse("on-failure:12", &restart));
	TEST_ASSERT_EQUAL(RESTART_ON_FAILURE, restart.policy);
	TEST_ASSERT_EQUAL_UINT(12, restart.max_retries);
}

static void test_parse_invalid(void)
{
	static const char *const invalid[] = {
		"",
		"yes",
		"Always",
		"always ",
		"always:3",
		"on-failure:",
		"on-failure3",
		"on-failure:-1",
		"on-failure:+1",
		"on-failure: 1",
		"on-failure:x",
		"on-failure:1x",
		"on-failure:1:2",
		"on-failure:99999999999999999999",
		"on-failure:4294967297",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(0, ocre_restart_parse(invalid[i], &restart), invalid[i]);
	}
}

static void test_policies(void)
{
	ocre_restart_parse("no", &restart);
	TEST_ASSERT_FALSE(ocre_restart_next(&restart, 0, 0));
	TEST_ASSERT_FALSE(ocre_restart_next(&restart, 1, 0));

	ocre_restart_parse("always", &restart);
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 0, 0));
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, 0));

	ocre_restart_parse("unless-stopped", &restart);
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 0, 0));
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, 0));

	ocre_restart_parse("on-failure", &restart);
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, 0));
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, -1, 0));
	TEST_ASSERT_FALSE(ocre_restart_next(&restart, 0, 0));
}

static void test_max_retries(void)
{
	ocre_restart_parse("on-failure:2", &restart);
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, 0));
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, LONG_RUN_MS));
	TEST_ASSERT_FALSE(ocre_restart_next(&restart, 1, 0));
}

static void test_delay(void)
{
	static const int delays[] = {100, 200, 400, 800, 1600, 3200, 6400, 12800, 25600, 51200, 60000, 60000};

	ocre_restart_parse("always", &restart);

	for (size_t i = 0; i < sizeof(delays) / sizeof(delays[0]); i++) {
		TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, LONG_RUN_MS - 1));
		TEST_ASSERT_EQUAL_INT(delays[i], restart.delay_ms);
	}

	/* It was running for long enough, so this is another problem */

	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, LONG_RUN_MS));
	TEST_ASSERT_EQUAL_INT(100, restart.delay_ms);
	TEST_ASSERT_TRUE(ocre_restart_next(&restart, 1, 0));
	TEST_ASSERT_EQUAL_INT(200, restart.delay_ms);
}

static void test_at_boot(void)
{
	static const struct {
		const char *policy;
		bool started;
		bool stopped;
		bool expected;
	} cases[] = {
		{"no", true, false, false},
		{"on-failure", true, false, false},
		{"on-failure:3", true, false, false},
		{"always", true, false, true},
		{"unless-stopped", true, false, true},

		/* The user stopped it, and wants to start it again only with one of the policies */
		{"always", true, true, true},
		{"unless-stopped", true, true, false},

		/* It was only created */
		{"always", false, true, false},
		{"unless-stopped", false, true, false},
		{"always", false, false, false},
		{"unless-stopped", false, false, false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_restart_parse(cases[i].policy, &restart));
		TEST_ASSERT_EQUAL_MESSAGE(cases[i].expected,
					  ocre_restart_at_boot(&restart, cases[i].started, cases[i].stopped),
					  cases[i].policy);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_parse);
	RUN_TEST(test_parse_invalid);
	RUN_TEST(test_policies);
	RUN_TEST(test_max_retries);
	RUN_TEST(test_delay);
	RUN_TEST(test_at_boot);
	return UNITY_END();
}
