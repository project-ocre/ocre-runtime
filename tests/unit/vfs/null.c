/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver null */

#include <unity.h>

#include "mounted.h"

void setUp(void)
{
}

void tearDown(void)
{
	mounted_destroy();
}

static void test_null(void)
{
	struct ocre_vfs_stat st;
	int64_t timeout;

	TEST_ASSERT_FALSE(mounted_create("null,size=1"));
	TEST_ASSERT_TRUE(mounted_create("null"));

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	mounted_expect(file, "");
	TEST_ASSERT_EQUAL_INT(5, mounted_write(file, "hello"));
	mounted_expect(file, "");
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_CHARACTER_DEVICE && !st.size);
	ocre_vfs_close(file);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_null);

	return UNITY_END();
}
