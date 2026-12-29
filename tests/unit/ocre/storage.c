/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Lists of the volumes. Check ocre/context.h. */

#include <string.h>

#include <unity.h>

#include <ocre/ocre.h>

#include "fail_alloc.h"
#include "files.h"
#include "ocre_fixture.h"

static char listed[1024];
static int listed_count;

void setUp(void)
{
	ocre_fixture_set_up();
	listed[0] = '\0';
	listed_count = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_fixture_tear_down();
}

static void add_volume(void *arg, const char *name)
{
	TEST_ASSERT_EQUAL_PTR(listed, arg);
	strcat(listed, name);
	strcat(listed, "\n");
	listed_count++;
}

static void test_volumes(void)
{
	/* There is no directory until there is a volume */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_volumes(context, add_volume, listed, NULL));
	TEST_ASSERT_EQUAL_INT(0, listed_count);

	tmp_mkdir("volumes");
	tmp_mkdir("volumes/data");
	tmp_mkdir("volumes/other");
	tmp_mkdir("volumes/.hidden");
	tmp_write("volumes/file", "abc", 3);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_volumes(context, add_volume, listed, NULL));
	TEST_ASSERT_NOT_NULL(strstr(listed, "data\n"));
	TEST_ASSERT_NOT_NULL(strstr(listed, "other\n"));
	TEST_ASSERT_EQUAL_INT(2, listed_count);

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_volumes(NULL, add_volume, listed, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_volumes(context, NULL, NULL, NULL));
}

static void test_without_memory(void)
{
	tmp_mkdir("volumes");
	tmp_mkdir("volumes/a");

	/* The path of the directory, and the path of what is in it */

	for (int i = 1; i <= 2; i++) {
		fail_alloc_start(i);
		int result = ocre_context_get_volumes(context, add_volume, listed, NULL);
		TEST_ASSERT_TRUE(fail_alloc_stop());
		TEST_ASSERT_LESS_THAN_INT(0, result);
	}

	TEST_ASSERT_EQUAL_INT(0, listed_count);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_volumes);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
