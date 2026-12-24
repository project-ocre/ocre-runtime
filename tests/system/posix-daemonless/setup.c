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

#include <ocre/ocre.h>

#define CONTAINERS_DIR "./src/ocre/var/lib/ocre/containers"

#define MAX_CONTAINERS 100

/* The tests are compiled with setUp and tearDown renamed to these */
extern void test_setUp(void);
extern void test_tearDown(void);

/* The containers stay in the working directory after the context is closed, so remove what is left */
static int remove_all(void)
{
	int ret = 0;
	struct ocre_container *containers[MAX_CONTAINERS];

	struct ocre_context *context = ocre_create_context(NULL);
	if (!context) {
		return -1;
	}

	int count = ocre_context_get_containers(context, containers, MAX_CONTAINERS);

	for (int i = 0; i < count; i++) {
		if (ocre_container_get_status(containers[i]) == OCRE_CONTAINER_STATUS_RUNNING) {
			ocre_container_kill(containers[i]);
			ocre_container_wait(containers[i], NULL);
		}

		if (ocre_context_remove_container(context, containers[i])) {
			ret = -1;
		}
	}

	ocre_destroy_context(context);

	return count < 0 ? -1 : ret;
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

	remove_all();

	test_setUp();
}

void tearDown(void)
{
	test_tearDown();

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, remove_all(), "Failed to remove the containers");

	/* A container that is automatically removed is gone before all of its files are */

	for (int i = 0; i < 100 && count_files(); i++) {
		usleep(20000);
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_files(), "There are files left from the containers");
}
