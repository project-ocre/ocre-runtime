/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What is known about a container after a loss of power. The rest is in the system tests. */

#include <stdbool.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "store.h"

#include "files.h"

static struct store_entry entry;

/* What is in the directory, the last time that it was written to the disk */
static bool on_disk;

int __real_fsync(int fd);

int __wrap_fsync(int fd)
{
	struct stat st;

	if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) {
		on_disk = tmp_exists("c/restart");
	}

	return __real_fsync(fd);
}

void setUp(void)
{
	tmp_dir_create();
	tmp_mkdir("c");
	tmp_write("c/config", "image=a", 7);
	TEST_ASSERT_EQUAL_INT(0, ocre_store_open(tmp_dir, "c", &entry));
	on_disk = false;
}

void tearDown(void)
{
	ocre_store_close(&entry);
	tmp_dir_remove();
}

static void test_restart(void)
{
	TEST_ASSERT_FALSE(ocre_store_get_restart(&entry));

	/* If the policy is "no", there is nothing to forget */

	ocre_store_set_restart(&entry, false);
	TEST_ASSERT_FALSE(ocre_store_get_restart(&entry));

	for (int i = 0; i < 2; i++) {
		ocre_store_set_restart(&entry, true);
		TEST_ASSERT_TRUE(ocre_store_get_restart(&entry));
		TEST_ASSERT_TRUE(on_disk);

		ocre_store_set_restart(&entry, false);
		TEST_ASSERT_FALSE(ocre_store_get_restart(&entry));
		TEST_ASSERT_FALSE(on_disk);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_restart);
	return UNITY_END();
}
