/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include "../remove_all.h"

#define CONTAINERS_DIR "./src/ocre/var/lib/ocre/containers"

/* The tests are compiled with setUp and tearDown renamed to these */
extern void test_setUp(void);
extern void test_tearDown(void);

static int count_files(void)
{
	int count = 0;
	const struct dirent *entry;

	DIR *dir = opendir(CONTAINERS_DIR);
	if (!dir) {
		return -1;
	}

	while ((entry = readdir(dir))) {
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
			count++;
		}
	}

	closedir(dir);

	return count;
}

void setUp(void)
{
	/* In case the previous run was interrupted */

	remove_all_containers();

	test_setUp();
}

void tearDown(void)
{
	test_tearDown();

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, remove_all_containers(), "Failed to remove the containers");

	/* A container that is automatically removed is gone before all of its files are */

	for (int i = 0; i < 100 && count_files(); i++) {
		usleep(20000);
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_files(), "There are files left from the containers");
}
