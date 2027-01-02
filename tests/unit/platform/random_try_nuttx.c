/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ocre_platform_random_try() of NuttX, which only depends on the options of the build. So there is one test for each
 * case, and the options of the firmware do not count. SECURE_FLAGS is the device that has numbers for keys with these
 * options. If it is not defined, there is none.
 */

#include <errno.h>
#include <string.h>
#include <sys/random.h>
#include <sys/types.h>

#include <unity.h>

#include <ocre/platform/config.h>
#include <ocre/platform/random.h>

#undef CONFIG_DEV_RANDOM
#undef CONFIG_DEV_URANDOM_ARCH
#undef CONFIG_DEV_URANDOM_RANDOM_POOL
#undef CONFIG_DEV_URANDOM_XORSHIFT128
#undef CONFIG_BOARD_INITRNGSEED
#undef CONFIG_OCRE_VFS_RANDOM_TEST

#if defined(CASE_RANDOM)
#define CONFIG_DEV_RANDOM	       1
#define CONFIG_DEV_URANDOM_XORSHIFT128 1
#define SECURE_FLAGS		       GRND_RANDOM
#elif defined(CASE_ARCH)
#define CONFIG_DEV_URANDOM_ARCH 1
#define SECURE_FLAGS		0
#elif defined(CASE_SEED)
#define CONFIG_DEV_URANDOM_RANDOM_POOL 1
#define CONFIG_BOARD_INITRNGSEED       1
#define SECURE_FLAGS		       0
#elif defined(CASE_POOL)
#define CONFIG_DEV_URANDOM_RANDOM_POOL 1
#elif defined(CASE_CALCULATED)
#define CONFIG_DEV_URANDOM_XORSHIFT128 1
#elif defined(CASE_TEST)
#define CONFIG_DEV_URANDOM_XORSHIFT128 1
#define CONFIG_OCRE_VFS_RANDOM_TEST    1
#define SECURE_FLAGS		       0
#endif

#include "../../../src/platform/nuttx/random_try.c"

/* Which device fails, and how: with this error, or 0 for the end of the file */

static unsigned int failing_flags;
static int error;
static bool interrupted;

ssize_t __wrap_getrandom(void *buffer, size_t size, unsigned int flags)
{
	if (interrupted) {
		interrupted = false;
		errno = EINTR;
		return -1;
	}

	if (flags == failing_flags) {
		errno = error;
		return error ? -1 : 0;
	}

	/* Not everything at once */

	size = size > 3 ? 3 : size;
	memset(buffer, flags == GRND_RANDOM ? 'r' : 'u', size);

	return (ssize_t)size;
}

void setUp(void)
{
	failing_flags = ~0U;
	error = EIO;
	interrupted = false;
}

void tearDown(void)
{
}

static void expect(int rc, const char *content, bool secure)
{
	char buffer[9] = "--------";

	TEST_ASSERT_EQUAL_INT(rc, ocre_platform_random_try(buffer, 7, secure));

	if (!rc) {
		TEST_ASSERT_EQUAL_MEMORY(content, buffer, 8);
	}
}

#ifdef SECURE_FLAGS

static void test_secure(void)
{
	const char *const content = SECURE_FLAGS == GRND_RANDOM ? "rrrrrrr-" : "uuuuuuu-";

	expect(0, content, true);
	interrupted = true;
	expect(0, content, true);
	expect(0, content, false);
}

static void test_failure(void)
{
	failing_flags = SECURE_FLAGS;
	expect(-EIO, NULL, true);

	/* If there is another device, this uses it */

	if (SECURE_FLAGS == GRND_RANDOM) {
		expect(0, "uuuuuuu-", false);
	} else {
		expect(-EIO, NULL, false);
	}

	error = 0;
	expect(-EIO, NULL, true);
}

#else

static void test_secure(void)
{
	expect(-ENOTSUP, NULL, true);
	expect(0, "uuuuuuu-", false);
}

static void test_failure(void)
{
	failing_flags = 0;

	/* With -ENOTSUP, the driver would suggest the option nowait, which is already there */

	expect(-EIO, NULL, false);
	expect(-ENOTSUP, NULL, true);
}

#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_secure);
	RUN_TEST(test_failure);

	return UNITY_END();
}
