/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What is known about a container after a loss of power. The rest is in the system tests. */

#include <errno.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "store.h"

#include "files.h"

static struct store_entry entry;

/* What is in the directory, the last time that it was written to the disk */
static bool on_disk;

/* There is no space for a new file: how many of the next calls fail */
static int failures;

int __real_fsync(int fd);

int __wrap_fsync(int fd)
{
	struct stat st;

	if (failures > 0) {
		failures--;
		errno = ENOSPC;
		return -1;
	}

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
	failures = 0;
}

void tearDown(void)
{
	ocre_store_close(&entry);
	tmp_dir_remove();
}

/* The container can have filled the disk. How it ended must not be lost. */
static void test_status_on_full_disk(void)
{
	struct store_status status = {.exit_status = 137 << 8};

	TEST_ASSERT_EQUAL_INT(0, ocre_store_write_status(&entry, &status));

	failures = 1;
	status = (struct store_status){.exit_status = 1 << 8, .stopped = true};
	TEST_ASSERT_EQUAL_INT(0, ocre_store_write_status(&entry, &status));
	status = (struct store_status){0};
	TEST_ASSERT_EQUAL_INT(0, ocre_store_read_status(&entry, &status));
	TEST_ASSERT_EQUAL_INT(1 << 8, status.exit_status);
	TEST_ASSERT_TRUE(status.stopped);

	/* It is shorter, so nothing of the old one stays */

	status = (struct store_status){0};
	failures = 1;
	TEST_ASSERT_EQUAL_INT(0, ocre_store_write_status(&entry, &status));
	TEST_ASSERT_TRUE(tmp_exists("c/status"));
	TEST_ASSERT_FALSE(tmp_exists("c/.status"));
	status.stopped = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_store_read_status(&entry, &status));
	TEST_ASSERT_EQUAL_INT(0, status.exit_status);
	TEST_ASSERT_FALSE(status.stopped);

	/* Without a file, there is no space for it */

	ocre_store_clear_status(&entry);
	failures = 1;
	TEST_ASSERT_EQUAL_INT(-1, ocre_store_write_status(&entry, &status));

	/* It has to be on the disk, also if it goes into the old file */

	TEST_ASSERT_EQUAL_INT(0, ocre_store_write_status(&entry, &status));
	failures = 2;
	TEST_ASSERT_EQUAL_INT(-1, ocre_store_write_status(&entry, &status));
	TEST_ASSERT_EQUAL_INT(0, failures);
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

/* What cannot be opened is not always missing */
static void test_open_errors(void)
{
	static const struct {
		const char *id;
		int error;
	} containers[] = {
		{"missing", ENOENT}, {"empty", ENOENT}, {"file", ENOENT}, {"../c", ENOENT}, {"unreadable", ELOOP},
	};

	tmp_mkdir("empty");
	tmp_write("file", "", 0);
	tmp_mkdir("unreadable");
	TEST_ASSERT_EQUAL_INT(0, symlink("config", tmp_path("unreadable/config")));

	for (size_t i = 0; i < sizeof(containers) / sizeof(containers[0]); i++) {
		struct store_entry other;

		errno = 0;
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, ocre_store_open(tmp_dir, containers[i].id, &other), containers[i].id);
		TEST_ASSERT_EQUAL_INT_MESSAGE(containers[i].error, errno, containers[i].id);
		TEST_ASSERT_EQUAL_INT(-1, other.dir);
		TEST_ASSERT_EQUAL_INT(-1, other.config);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_status_on_full_disk);
	RUN_TEST(test_restart);
	RUN_TEST(test_open_errors);
	return UNITY_END();
}
