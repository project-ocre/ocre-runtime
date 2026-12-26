/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Helpers of the Ocre Library, and ocre_is_valid_name() */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/common.h>

#include "container_directory.h"
#include "util/rm_rf.h"
#include "util/string_array.h"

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

/* Names. Check "ID Validation" in docs/cli/commands.md. */

static void test_valid_names(void)
{
	static const char *const names[] = {"a", "0", "_", "-", "hello.wasm", "a.b_c-d.0", "a..b", "a.", "-n", "__"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		TEST_ASSERT_TRUE_MESSAGE(ocre_is_valid_name(names[i]), names[i]);
	}
}

static void test_invalid_names(void)
{
	TEST_ASSERT_FALSE(ocre_is_valid_name(NULL));
	TEST_ASSERT_FALSE(ocre_is_valid_name(""));
	TEST_ASSERT_FALSE(ocre_is_valid_name("."));
	TEST_ASSERT_FALSE(ocre_is_valid_name(".."));
	TEST_ASSERT_FALSE(ocre_is_valid_name(".a"));
}

static void test_name_characters(void)
{
	/* The invalid character can be at the beginning, in the middle, or at the end */

	for (int c = 1; c < 256; c++) {
		bool valid = strchr("abcdefghijklmnopqrstuvwxyz0123456789_-.", c) != NULL;

		const char first[] = {(char)c, 'a', '\0'};
		const char middle[] = {'a', (char)c, 'a', '\0'};
		const char last[] = {'a', (char)c, '\0'};

		TEST_ASSERT_EQUAL_INT_MESSAGE(valid && c != '.', !!ocre_is_valid_name(first), first);
		TEST_ASSERT_EQUAL_INT_MESSAGE(valid, !!ocre_is_valid_name(middle), middle);
		TEST_ASSERT_EQUAL_INT_MESSAGE(valid, !!ocre_is_valid_name(last), last);
	}
}

static void test_build_configuration(void)
{
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.version);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.build_info);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.build_date);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.commit_id);
	TEST_ASSERT_NOT_EQUAL('\0', ocre_build_configuration.version[0]);
}

/* String arrays */

static void test_string_array_size(void)
{
	const char *empty[] = {NULL};
	const char *two[] = {"a", "", NULL};

	TEST_ASSERT_EQUAL_size_t(0, ocre_util_string_array_size(NULL));
	TEST_ASSERT_EQUAL_size_t(1, ocre_util_string_array_size(empty));
	TEST_ASSERT_EQUAL_size_t(3, ocre_util_string_array_size(two));
}

static void test_string_array_dup(void)
{
	char string[] = "one";
	const char *array[] = {string, "", "three", NULL};

	char **copy = ocre_util_string_array_deep_dup(array);
	TEST_ASSERT_NOT_NULL(copy);
	string[0] = 'x';

	TEST_ASSERT_EQUAL_STRING("one", copy[0]);
	TEST_ASSERT_EQUAL_STRING("", copy[1]);
	TEST_ASSERT_EQUAL_STRING("three", copy[2]);
	TEST_ASSERT_NULL(copy[3]);

	ocre_util_string_array_free(copy);
}

static void test_string_array_dup_empty(void)
{
	const char *empty[] = {NULL};

	char **copy = ocre_util_string_array_deep_dup(empty);
	TEST_ASSERT_NOT_NULL(copy);
	TEST_ASSERT_NULL(copy[0]);
	ocre_util_string_array_free(copy);

	TEST_ASSERT_NULL(ocre_util_string_array_deep_dup(NULL));
	ocre_util_string_array_free(NULL);
}

static void test_string_array_dup_without_memory(void)
{
	const char *array[] = {"one", "two", "three", NULL};

	for (int n = 1; n <= 4; n++) {
		fail_alloc_start(n);
		TEST_ASSERT_NULL(ocre_util_string_array_deep_dup(array));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}
}

static void test_string_array_lookup(void)
{
	const char *array[] = {"one", "two", NULL};
	const char *empty[] = {NULL};

	TEST_ASSERT_EQUAL_PTR(array[0], ocre_util_string_array_lookup(array, "one"));
	TEST_ASSERT_EQUAL_PTR(array[1], ocre_util_string_array_lookup(array, "two"));
	TEST_ASSERT_NULL(ocre_util_string_array_lookup(array, "on"));
	TEST_ASSERT_NULL(ocre_util_string_array_lookup(array, "one "));
	TEST_ASSERT_NULL(ocre_util_string_array_lookup(array, NULL));
	TEST_ASSERT_NULL(ocre_util_string_array_lookup(empty, "one"));
	TEST_ASSERT_NULL(ocre_util_string_array_lookup(NULL, "one"));
}

/* Recursive removal */

static int removed_while_open;

int __real_rmdir(const char *path);

/* On Linux, this also works if the directory is open. Other systems refuse it. */
int __wrap_rmdir(const char *path)
{
	struct stat st, opened;

	/* More than the test ever opens */

	for (int fd = 0; fd < 256 && !stat(path, &st); fd++) {
		if (!fstat(fd, &opened) && opened.st_dev == st.st_dev && opened.st_ino == st.st_ino) {
			removed_while_open++;
		}
	}

	return __real_rmdir(path);
}

static void create_tree(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/a");
	tmp_mkdir("tree/a/b");
	tmp_mkdir("tree/a/b/c");
	tmp_mkdir("tree/d");
	tmp_write("tree/file", "x", 1);
	tmp_write("tree/.hidden", "x", 1);
	tmp_write("tree/a/file", "x", 1);
	tmp_write("tree/a/b/c/file", "x", 1);
}

static void test_rm_rf_tree(void)
{
	create_tree();
	tmp_write("tree2", "x", 1);

	int fds = count_open_fds();
	removed_while_open = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(0, removed_while_open);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

	TEST_ASSERT_FALSE(tmp_exists("tree"));
	TEST_ASSERT_TRUE(tmp_exists("tree2"));
}

static void test_rm_rf_file(void)
{
	tmp_write("file", "x", 1);

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("file")));
	TEST_ASSERT_FALSE(tmp_exists("file"));
}

static void test_rm_rf_errors(void)
{
	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(tmp_path("missing")));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);

	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(NULL));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);
}

/* A container can create links in its filesystem. Never remove what is outside of it. */
static void test_rm_rf_does_not_follow_links(void)
{
	tmp_mkdir("outside");
	tmp_write("outside/file", "x", 1);
	tmp_mkdir("tree");
	TEST_ASSERT_EQUAL_INT(0, symlink("../outside", tmp_path("tree/to-directory")));
	TEST_ASSERT_EQUAL_INT(0, symlink(tmp_path("outside/file"), tmp_path("tree/to-file")));
	TEST_ASSERT_EQUAL_INT(0, symlink("missing", tmp_path("tree/dangling")));
	TEST_ASSERT_EQUAL_INT(0, symlink("outside", tmp_path("link")));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("link")));
	TEST_ASSERT_FALSE(tmp_exists("link"));

	TEST_ASSERT_TRUE(tmp_exists("outside/file"));
}

static void test_rm_rf_without_memory(void)
{
	int fds = count_open_fds();

	create_tree();

	for (int n = 1;; n++) {
		fail_alloc_start(n);
		int result = ocre_util_rm_rf(tmp_path("tree"));

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT(0, result);
			TEST_ASSERT_GREATER_THAN_INT(3, n);
			break;
		}

		TEST_ASSERT_EQUAL_INT(-1, result);
		TEST_ASSERT_EQUAL_INT(ENOMEM, errno);
		TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
		TEST_ASSERT_TRUE(tmp_exists("tree"));
	}

	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

/* The directory of a container */

static void test_remove_container_directory(void)
{
	create_tree();
	tmp_mkdir("tree2");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_directory_remove(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
	TEST_ASSERT_FALSE(tmp_exists(".removed-0"));
	TEST_ASSERT_TRUE(tmp_exists("tree2"));
}

static void test_remove_container_directory_with_leftovers(void)
{
	/* Another process is still removing these, or it did not finish */

	tmp_mkdir(".removed-0");
	tmp_write(".removed-0/file", "x", 1);
	tmp_mkdir(".removed-1");
	create_tree();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_directory_remove(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
	TEST_ASSERT_TRUE(tmp_exists(".removed-0/file"));
	TEST_ASSERT_TRUE(tmp_exists(".removed-1"));
	TEST_ASSERT_FALSE(tmp_exists(".removed-2"));
}

static void test_remove_container_directory_errors(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_directory_remove(tmp_path("missing")));
	TEST_ASSERT_FALSE(tmp_exists(".removed-0"));

	/* Without memory for the new name, it is removed in its place */

	create_tree();
	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_directory_remove(tmp_path("tree")));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_valid_names);
	RUN_TEST(test_invalid_names);
	RUN_TEST(test_name_characters);
	RUN_TEST(test_build_configuration);
	RUN_TEST(test_string_array_size);
	RUN_TEST(test_string_array_dup);
	RUN_TEST(test_string_array_dup_empty);
	RUN_TEST(test_string_array_dup_without_memory);
	RUN_TEST(test_string_array_lookup);
	RUN_TEST(test_rm_rf_tree);
	RUN_TEST(test_rm_rf_file);
	RUN_TEST(test_rm_rf_errors);
	RUN_TEST(test_rm_rf_does_not_follow_links);
	RUN_TEST(test_rm_rf_without_memory);
	RUN_TEST(test_remove_container_directory);
	RUN_TEST(test_remove_container_directory_with_leftovers);
	RUN_TEST(test_remove_container_directory_errors);
	return UNITY_END();
}
