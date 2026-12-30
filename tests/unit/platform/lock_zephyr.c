/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The lock of a working directory on Zephyr, which is a list in memory, because Zephyr has no locks for files */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

#include <unity.h>

#include <ocre/platform/lock.h>
#include <ocre/platform/path.h>

#include "fail_alloc.h"

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
}

static void assert_busy(const char *path, bool shared)
{
	errno = 0;
	TEST_ASSERT_EQUAL_INT_MESSAGE(-1, ocre_platform_lock_directory(path, shared), path);
	TEST_ASSERT_EQUAL_INT(EBUSY, errno);
}

/* Zephyr has no links and no current directory, so these are all the ways to name a directory */
static void test_other_names_of_the_directory(void)
{
	static const char *const same[] = {
		"/lfs/ocre",	"/lfs/ocre/",	    "/lfs//ocre",	   "//lfs/ocre//",   "/lfs/ocre/.",
		"/lfs/./ocre",	"/./lfs/ocre/./.",  "/lfs/x/../ocre",	   "/lfs/ocre/x/..", "/lfs/ocre/x/../",
		"/../lfs/ocre", "/lfs/../lfs/ocre", "/a/b/../../lfs/ocre",
	};
	static const char *const others[] = {
		"/lfs/ocre2", "/lfs/ocr", "/lfs", "/lfs/ocre/x", "/lfs/ocre/..", "/lfs/ocre/...", "/lfs/.ocre", "/",
	};

	const int handle = ocre_platform_lock_directory("/lfs/ocre", false);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, handle);

	for (size_t i = 0; i < sizeof(same) / sizeof(same[0]); i++) {
		assert_busy(same[i], false);
	}

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		const int other = ocre_platform_lock_directory(others[i], false);
		TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, other, others[i]);
		TEST_ASSERT_NOT_EQUAL_INT(handle, other);
		ocre_platform_unlock_directory(other);
	}

	/* It is free again when it is released, also under another name */

	ocre_platform_unlock_directory(handle);

	const int again = ocre_platform_lock_directory("/lfs/ocre/.", false);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, again);
	assert_busy("/lfs/ocre", false);
	ocre_platform_unlock_directory(again);
}

/* This finds out if two mounts have the same file */
static void test_real_path(void)
{
	static const char *const paths[][2] = {
		{"/lfs/ocre", "/lfs/ocre"}, {"//lfs/./x/..//ocre/", "/lfs/ocre"}, {"/", "/"}, {"//", "/"},
		{"/lfs/..", "/"},
	};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		char *real = ocre_platform_real_path(paths[i][0]);

		TEST_ASSERT_EQUAL_STRING(paths[i][1], real);
		free(real);
	}
}

static void test_shared(void)
{
	const int first = ocre_platform_lock_directory("/lfs/ocre", true);
	const int second = ocre_platform_lock_directory("/lfs/ocre/", true);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, first);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, second);
	TEST_ASSERT_NOT_EQUAL_INT(first, second);

	assert_busy("/lfs/ocre", false);
	ocre_platform_unlock_directory(first);
	assert_busy("/lfs/ocre", false);
	ocre_platform_unlock_directory(second);

	const int exclusive = ocre_platform_lock_directory("/lfs/ocre", false);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, exclusive);
	assert_busy("/lfs/ocre", true);
	ocre_platform_unlock_directory(exclusive);
}

/* ocre_create_context() also calls it with the -1 of a lock that failed */
static void test_unlock_nothing(void)
{
	const int handle = ocre_platform_lock_directory("/lfs/ocre", false);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, handle);

	ocre_platform_unlock_directory(-1);
	ocre_platform_unlock_directory(handle + 1000);
	assert_busy("/lfs/ocre", false);

	ocre_platform_unlock_directory(handle);
	ocre_platform_unlock_directory(handle);
}

static void test_without_memory(void)
{
	fail_alloc_start(1);
	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_lock_directory("/lfs/ocre", false));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL_INT(ENOMEM, errno);

	/* And it is not locked */

	const int handle = ocre_platform_lock_directory("/lfs/ocre", false);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, handle);
	ocre_platform_unlock_directory(handle);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_other_names_of_the_directory);
	RUN_TEST(test_real_path);
	RUN_TEST(test_shared);
	RUN_TEST(test_unlock_nothing);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
