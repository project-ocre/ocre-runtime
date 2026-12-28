/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ocre_platform_random_try() of NuttX, which only depends on the options of the build. SECURE_FLAGS is the device that
 * has numbers for keys with these options. If it is not defined, there is none.
 */

#include <errno.h>
#include <string.h>
#include <sys/random.h>
#include <sys/types.h>

#include <unity.h>

#include <ocre/platform/random.h>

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
