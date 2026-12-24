/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Functions that each platform has to provide, as defined in docs/Platform.md. This is built once for each
 * implementation of ocre_platform_load_file().
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/file.h>
#include <ocre/platform/lstat.h>
#include <ocre/platform/random.h>
#include <ocre/platform/memory.h>

#include "fail_alloc.h"
#include "files.h"

void setUp(void)
{
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();
	tmp_dir_remove();
}

static void check_load(size_t size)
{
	uint8_t *data = malloc(size);
	TEST_ASSERT_NOT_NULL(data);

	for (size_t i = 0; i < size; i++) {
		data[i] = (uint8_t)(i * 31 + i / 251);
	}

	tmp_write("file", data, size);

	int fds = count_open_fds();
	size_t loaded_size = 0;
	void *loaded = ocre_platform_load_file(tmp_path("file"), &loaded_size);

	TEST_ASSERT_NOT_NULL(loaded);
	TEST_ASSERT_EQUAL_size_t(size, loaded_size);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data, loaded, size));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(loaded, loaded_size));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

	free(data);
}

static void test_load_file(void)
{
	check_load(1);
	check_load(4095);
	check_load(4096);
	check_load(4097);
}

static void test_load_large_file(void)
{
	check_load(5 * 1024 * 1024 + 3);
}

/* The runtime engine changes the image in memory while it loads it */
static void test_load_file_is_a_private_copy(void)
{
	size_t size;

	tmp_write("file", "abc", 3);

	char *first = ocre_platform_load_file(tmp_path("file"), &size);
	char *second = ocre_platform_load_file(tmp_path("file"), &size);
	TEST_ASSERT_NOT_NULL(first);
	TEST_ASSERT_NOT_NULL(second);

	first[0] = 'x';
	TEST_ASSERT_EQUAL_CHAR('a', second[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(first, size));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(second, size));

	char *third = ocre_platform_load_file(tmp_path("file"), &size);
	TEST_ASSERT_NOT_NULL(third);
	TEST_ASSERT_EQUAL_CHAR('a', third[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(third, size));
}

static void test_load_file_errors(void)
{
	size_t size;
	int fds = count_open_fds();

	tmp_write("empty", "", 0);
	tmp_mkdir("directory");

	TEST_ASSERT_NULL(ocre_platform_load_file(NULL, &size));
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("missing"), &size));
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("empty"), &size));
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("directory"), &size));

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_load_file_without_memory(void)
{
	size_t size = 0;
	int fds = count_open_fds();

	tmp_write("file", "abc", 3);

	/* mmap() does not need this allocation, so there it works */

	fail_alloc_start(1);
	void *buffer = ocre_platform_load_file(tmp_path("file"), &size);

	if (fail_alloc_stop()) {
		TEST_ASSERT_NULL(buffer);
	} else {
		TEST_ASSERT_NOT_NULL(buffer);
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(buffer, size));
	}

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_unload_nothing(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(NULL, 0));
}

static void test_lstat(void)
{
	struct stat st;

	tmp_write("file", "abc", 3);
	TEST_ASSERT_EQUAL_INT(0, symlink("file", tmp_path("link")));

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_lstat(tmp_path("file"), &st));
	TEST_ASSERT_TRUE(S_ISREG(st.st_mode));
	TEST_ASSERT_EQUAL_INT(3, st.st_size);

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_lstat(tmp_path("link"), &st));
	TEST_ASSERT_TRUE(S_ISLNK(st.st_mode));

	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_lstat(tmp_path("missing"), &st));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

static void test_random(void)
{
	unsigned char a[32] = {0}, b[32] = {0};

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(a, sizeof(a) - 1));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(b, sizeof(b) - 1));
	TEST_ASSERT_NOT_EQUAL(0, memcmp(a, b, sizeof(a)));

	/* Nothing beyond the end */

	TEST_ASSERT_EQUAL_UINT8(0, a[sizeof(a) - 1]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(NULL, 0));
}

static void test_user_memory(void)
{
	char *p = ocre_platform_malloc(4);
	TEST_ASSERT_NOT_NULL(p);
	memcpy(p, "abc", 4);

	p = ocre_platform_realloc(p, 100000);
	TEST_ASSERT_NOT_NULL(p);
	TEST_ASSERT_EQUAL_STRING("abc", p);
	memset(p, 0, 100000);

	ocre_platform_free(p);
	ocre_platform_free(NULL);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_load_file);
	RUN_TEST(test_load_large_file);
	RUN_TEST(test_load_file_is_a_private_copy);
	RUN_TEST(test_load_file_errors);
	RUN_TEST(test_load_file_without_memory);
	RUN_TEST(test_unload_nothing);
	RUN_TEST(test_lstat);
	RUN_TEST(test_random);
	RUN_TEST(test_user_memory);
	return UNITY_END();
}
