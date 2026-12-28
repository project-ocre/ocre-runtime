/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_random_try() of Linux, with a kernel that does what the test wants */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/random.h>
#include <sys/types.h>

#include <unity.h>

#include <ocre/platform/random.h>

static bool ready;
static int error;   /* The next call of getrandom() fails with it */
static size_t part; /* How much one call returns. 0 for everything */
static bool has_urandom;
static int urandom_reads;

ssize_t __wrap_getrandom(void *buffer, size_t size, unsigned int flags)
{
	/* If not, it could wait */

	TEST_ASSERT_EQUAL_UINT(GRND_NONBLOCK, flags);

	if (error || !ready) {
		errno = error ? error : EAGAIN;
		error = 0;
		return -1;
	}

	size = part && part < size ? part : size;
	memset(buffer, 'r', size);

	return (ssize_t)size;
}

int __real_open(const char *path, int flags, ...);

int __wrap_open(const char *path, int flags, ...)
{
	if (strcmp(path, "/dev/urandom")) {
		return __real_open(path, flags);
	}

	return __real_open(has_urandom ? "/dev/zero" : "/missing", flags);
}

ssize_t __real_read(int fd, void *buffer, size_t size);

ssize_t __wrap_read(int fd, void *buffer, size_t size)
{
	/* The first one is interrupted, and the next one only returns a part */

	if (!urandom_reads++) {
		errno = EINTR;
		return -1;
	}

	return __real_read(fd, buffer, size > 3 ? 3 : size);
}

void setUp(void)
{
	ready = true;
	error = 0;
	part = 0;
	has_urandom = true;
	urandom_reads = 0;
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

static void test_ready(void)
{
	expect(0, "rrrrrrr-", true);
	expect(0, "rrrrrrr-", false);

	/* In parts, and interrupted */

	part = 2;
	error = EINTR;
	expect(0, "rrrrrrr-", true);
	TEST_ASSERT_EQUAL_INT(0, urandom_reads);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random_try(NULL, 0, true));
}

static void test_not_ready(void)
{
	ready = false;
	expect(-EAGAIN, NULL, true);
	TEST_ASSERT_EQUAL_INT(0, urandom_reads);
	expect(0, "\0\0\0\0\0\0\0-", false);
	TEST_ASSERT_EQUAL_INT(4, urandom_reads);

	has_urandom = false;
	expect(-ENOENT, NULL, false);
}

static void test_failure(void)
{
	error = ENOSYS;
	expect(-ENOSYS, NULL, true);
	error = ENOSYS;
	expect(-ENOSYS, NULL, false);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ready);
	RUN_TEST(test_not_ready);
	RUN_TEST(test_failure);

	return UNITY_END();
}
