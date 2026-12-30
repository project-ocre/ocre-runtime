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
#include "../shared_heap.h"

#define WORKDIR	       "./src/ocre/var/lib/ocre"
#define CONTAINERS_DIR WORKDIR "/containers"

/* The tests are compiled with setUp and tearDown renamed to these */
extern void test_setUp(void);
extern void test_tearDown(void);

/* Some tests use Ocre in several threads. The process of a supervisor or of a container is then a copy of only one of
 * them, with the memory of all the others, and nobody there uses it anymore. The sanitizer for leaks reports this
 * memory. The program ocre has only one thread, so it does not have this. These are the threads of context.c, with all
 * that they have allocated.
 */
const char *__lsan_default_suppressions(void)
{
	return "leak:^stress_thread$\nleak:^wait_thread$\nleak:^kill_thread$\n";
}

/* Do not write which of them were used, because every message of a sanitizer is a failure */
const char *__lsan_default_options(void)
{
	return "print_suppressions=0";
}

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

	remove_shared_heap(WORKDIR);

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_files(), "There are files left from the containers");
}
