/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ocre_platform_random_try() of Zephyr, which only depends on the options of the build. So there is one test for each
 * case, and the options of the firmware do not count. SECURE_RESULT is what it returns for keys with these options.
 */

#include <errno.h>
#include <string.h>

#include <unity.h>
#include <zephyr/random/random.h>

#include <ocre/platform/random.h>

#undef CONFIG_CSPRNG_ENABLED
#undef CONFIG_TEST_CSPRNG_GENERATOR
#undef CONFIG_FAKE_ENTROPY_NATIVE_SIM
#undef CONFIG_OCRE_VFS_RANDOM_TEST

#if defined(CASE_HARDWARE)
#define CONFIG_CSPRNG_ENABLED 1
#define SECURE_RESULT	      0
#define SECURE_CONTENT	      "sss-"
#elif defined(CASE_SIMULATOR)
#define CONFIG_CSPRNG_ENABLED	       1
#define CONFIG_FAKE_ENTROPY_NATIVE_SIM 1
#define SECURE_RESULT		       (-ENOTSUP)
#define SECURE_CONTENT		       "ppp-"
#elif defined(CASE_TIMER)
#define CONFIG_TEST_CSPRNG_GENERATOR 1
#define SECURE_RESULT		     (-ENOTSUP)
#define SECURE_CONTENT		     "ppp-"
#elif defined(CASE_TEST)
#define CONFIG_OCRE_VFS_RANDOM_TEST 1
#define SECURE_RESULT		    0
#define SECURE_CONTENT		    "ppp-"
#endif

static int csrand_result;

/* The two functions of Zephyr. A firmware has the real ones too. */

#define sys_rand_get   fake_rand_get
#define sys_csrand_get fake_csrand_get

static void sys_rand_get(void *buffer, size_t size)
{
	memset(buffer, 'p', size);
}

static int __attribute__((unused)) sys_csrand_get(void *buffer, size_t size)
{
	if (!csrand_result) {
		memset(buffer, 's', size);
	}

	return csrand_result;
}

#include "../../../src/platform/zephyr/random_try.c"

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
