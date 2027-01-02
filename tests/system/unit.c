/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The unit tests on the boards, in one program. On Linux, each of them is a program: check tests/unit. The list is
 * tests/unit/unit_tests.py, and boards.py next to it makes unit_tests.h from it.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "board_wrap.h"
#include "files.h"
#include "unit_tests.h"
#include "worker.h"

/* The build gives these names to main(), setUp() and tearDown() of each test */

#define DECLARE(name)                                                                                                  \
	int name##_main(void);                                                                                         \
	void name##_set_up(void);                                                                                      \
	void name##_tear_down(void);

UNIT_TESTS(DECLARE)

#define DESCRIBE(name) {#name, name##_main, name##_set_up, name##_tear_down},

static const struct unit_test {
	const char *name;
	int (*main)(void);
	void (*set_up)(void);
	void (*tear_down)(void);
} tests[] = {UNIT_TESTS(DESCRIBE)};

/* The files that the tests read. For each of them, there is its path, its size and its content. Nothing is aligned. */

#define INCLUDE_FILE(file)                                                                                             \
	".asciz \"" file "\"\n"                                                                                        \
	".4byte 2f - 1f\n"                                                                                             \
	"1: .incbin \"" OCRE_TEST_ROOT "/" file "\"\n"                                                                 \
	"2:\n"

__asm__(".pushsection .rodata.unit_test_data, \"a\"\n"
	"unit_test_data:\n" UNIT_TEST_DATA(INCLUDE_FILE) ".byte 0\n"
							 ".popsection\n");

extern const char unit_test_data[];

static const struct unit_test *test = NULL;
static const char *without_cases = NULL;

void setUp(void)
{
	if (test) {
		test->set_up();
	}
}

void tearDown(void)
{
	if (test) {
		test->tear_down();
	}
}

char *read_repository_file(const char *path, size_t *size)
{
	const char *p = unit_test_data;

	while (*p) {
		uint32_t file_size;
		const bool found = !strcmp(p, path);

		p += strlen(p) + 1;
		memcpy(&file_size, p, sizeof(file_size));
		p += sizeof(file_size);

		if (found) {
			char *data = malloc(file_size + 1);

			TEST_ASSERT_NOT_NULL_MESSAGE(data, path);
			memcpy(data, p, file_size);
			data[file_size] = '\0';

			if (size) {
				*size = file_size;
			}

			return data;
		}

		p += file_size;
	}

	TEST_FAIL_MESSAGE(path);

	return NULL;
}

/* The temporary directory of a test is in this one */
static void test_create_directory(void)
{
	struct stat st;

	TEST_ASSERT_TRUE(!stat(OCRE_TEST_BOARD_DIRECTORY, &st) || !mkdir(OCRE_TEST_BOARD_DIRECTORY, 0755));
}

static void test_all_have_cases(void)
{
	TEST_ASSERT_NULL(without_cases);
}

int main(void)
{
	/* The system can still start its own threads, and some of them open a file that they keep. This must not happen
	 * in the middle of a test that counts the open files.
	 */

	while (!worker_others_sleep()) {
		usleep(1000);
	}

	UNITY_BEGIN();
	RUN_TEST(test_create_directory);

	for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		const UNITY_COUNTER_TYPE before = Unity.NumberOfTests;

		test = &tests[i];
		board_wrap_start(test->name);
		test->main();
		board_wrap_start(NULL);

		if (Unity.NumberOfTests == before) {
			without_cases = test->name;
		}
	}

	test = NULL;
	UnitySetTestFile(__FILE__);
	RUN_TEST(test_all_have_cases);

	return UNITY_END();
}
