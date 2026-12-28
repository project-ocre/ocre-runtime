/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ocre_platform_random_try() of Zephyr, which only depends on the options of the build. SECURE_RESULT is what it
 * returns for keys with these options.
 */

#include <errno.h>
#include <string.h>

#include <unity.h>
#include <zephyr/random/random.h>

#include <ocre/platform/random.h>

static int csrand_result;

/* The two functions of Zephyr */

void sys_rand_get(void *buffer, size_t size)
{
	memset(buffer, 'p', size);
}

int sys_csrand_get(void *buffer, size_t size)
{
	if (!csrand_result) {
		memset(buffer, 's', size);
	}

	return csrand_result;
}

void setUp(void)
{
	csrand_result = 0;
}

void tearDown(void)
{
}

static void expect(int rc, const char *content, bool secure)
{
	char buffer[5] = "----";

	TEST_ASSERT_EQUAL_INT(rc, ocre_platform_random_try(buffer, 3, secure));

	if (!rc) {
		TEST_ASSERT_EQUAL_STRING(content, buffer);
	}
}

static void test_secure(void)
{
	expect(SECURE_RESULT, SECURE_CONTENT, true);
	expect(0, SECURE_CONTENT, false);
}

/* The hardware fails */

static void test_failure(void)
{
	csrand_result = -EIO;
	expect(SECURE_CONTENT[0] == 's' ? -EIO : SECURE_RESULT, SECURE_CONTENT, true);
	expect(0, "ppp-", false);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_secure);
	RUN_TEST(test_failure);

	return UNITY_END();
}
