/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Helpers of the Ocre Library, and ocre_is_valid_name() */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/common.h>

#include "container_directory.h"
#include "util/directory.h"
#include "util/rm_rf.h"
#include "util/sha256_file.h"
#include "util/string_array.h"

#include "fail_alloc.h"
#include "files.h"

static void reset_wrappers(void);

void setUp(void)
{
	reset_wrappers();
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();
	tmp_dir_remove();
}

/* Names. Check "ID validation" in docs/using/cli/ocre.md. */

static void test_valid_names(void)
{
	static const char *const names[] = {"a", "0", "_", "a-", "hello.wasm", "a.b_c-d.0", "a..b", "a.", "n-n", "__"};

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

	/* A command would take these for an option */

	TEST_ASSERT_FALSE(ocre_is_valid_name("-"));
	TEST_ASSERT_FALSE(ocre_is_valid_name("-n"));
	TEST_ASSERT_FALSE(ocre_is_valid_name("--rm"));
}

static void test_name_characters(void)
{
	/* The invalid character can be at the beginning, in the middle, or at the end */

	for (int c = 1; c < 256; c++) {
		bool valid = strchr("abcdefghijklmnopqrstuvwxyz0123456789_-.", c) != NULL;

		const char first[] = {(char)c, 'a', '\0'};
		const char middle[] = {'a', (char)c, 'a', '\0'};
		const char last[] = {'a', (char)c, '\0'};

		TEST_ASSERT_EQUAL_INT_MESSAGE(valid && c != '.' && c != '-', !!ocre_is_valid_name(first), first);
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

/* Create a directory */

static bool read_only;
static int existing; /* How often it was tried to create a directory that is already there */

int __real_mkdir(const char *path, mode_t mode);

int __wrap_mkdir(const char *path, mode_t mode)
{
	if (read_only) {
		errno = EROFS;
		return -1;
	}

	const int rc = __real_mkdir(path, mode);

	existing += rc && errno == EEXIST;

	return rc;
}

static void test_create_directory(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_util_create_directory(tmp_path("new"), NULL));
	TEST_ASSERT_TRUE(tmp_exists("new"));

	/* Zephyr would log an error for each mkdir() of a directory that is already there */

	existing = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_create_directory(tmp_path("new"), NULL));
	TEST_ASSERT_EQUAL_INT(0, existing);

	tmp_write("file", "x", 1);
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_create_directory(tmp_path("file"), NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_create_directory(tmp_path("missing/new"), NULL));

	/* The directories can be prepared before, in a file system that cannot be written. The systems do not have the
	 * same error for this.
	 */

	read_only = true;
	const int rc = ocre_util_create_directory(tmp_path("new"), NULL);
	const int rc_missing = ocre_util_create_directory(tmp_path("other"), NULL);
	const int error = errno;
	read_only = false;

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(-1, rc_missing);
	TEST_ASSERT_EQUAL_INT(EROFS, error);
}

/* Recursive removal */

static int removed_while_open;
static const char *fail_rmdir; /* The name of a directory that cannot be removed, or NULL */
static int open_directories;
static int max_open_directories;

int __real_rmdir(const char *path);
DIR *__real_opendir(const char *path);
int __real_closedir(DIR *dir);

DIR *__wrap_opendir(const char *path)
{
	DIR *dir = __real_opendir(path);

	if (dir && ++open_directories > max_open_directories) {
		max_open_directories = open_directories;
	}

	return dir;
}

int __wrap_closedir(DIR *dir)
{
	open_directories--;

	return __real_closedir(dir);
}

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

	const char *name = strrchr(path, '/');

	if (fail_rmdir && name && !strcmp(name + 1, fail_rmdir)) {
		errno = EACCES;
		return -1;
	}

	return __real_rmdir(path);
}

static void reset_wrappers(void)
{
	removed_while_open = 0;
	fail_rmdir = NULL;
	open_directories = 0;
	max_open_directories = 0;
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

/* Some systems have few open directories for the whole device, and a container chooses how deep its tree is */
static void test_rm_rf_deep_tree(void)
{
	char path[256] = "tree";

	tmp_mkdir(path);

	for (int i = 0; i < 40; i++) {
		char file[300];

		strcat(path, i % 2 ? "/a" : "/b");
		tmp_mkdir(path);
		snprintf(file, sizeof(file), "%s/file", path);
		tmp_write(file, "x", 1);
		snprintf(file, sizeof(file), "%s/z", path);
		tmp_mkdir(file);
	}

	max_open_directories = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(1, max_open_directories);
	TEST_ASSERT_EQUAL_INT(0, open_directories);
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

/* Everything else is still removed */
static void test_rm_rf_directory_that_stays(void)
{
	static const char *const stays[] = {"a", "b", "d", "c"};

	for (size_t i = 0; i < sizeof(stays) / sizeof(stays[0]); i++) {
		create_tree();
		tmp_mkdir("tree/a/z");
		tmp_write("tree/a/z/file", "x", 1);

		fail_rmdir = stays[i];
		const int rc = ocre_util_rm_rf(tmp_path("tree"));
		fail_rmdir = NULL;

		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, stays[i]);
		TEST_ASSERT_EQUAL_INT(0, open_directories);
		TEST_ASSERT_TRUE(tmp_exists("tree"));
		TEST_ASSERT_FALSE(tmp_exists("tree/file"));
		TEST_ASSERT_FALSE(tmp_exists("tree/.hidden"));
		TEST_ASSERT_FALSE(tmp_exists("tree/a/file"));
		TEST_ASSERT_FALSE(tmp_exists("tree/a/z"));
		TEST_ASSERT_FALSE(tmp_exists("tree/a/b/c/file"));
		TEST_ASSERT_EQUAL(i == 2, tmp_exists("tree/d"));
		TEST_ASSERT_EQUAL(i != 2, tmp_exists("tree/a"));
		TEST_ASSERT_EQUAL(i == 1 || i == 3, tmp_exists("tree/a/b"));
		TEST_ASSERT_EQUAL(i == 3, tmp_exists("tree/a/b/c"));

		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	}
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

/* The digest of a file */

static void test_sha256_file(void)
{
	static char data[3000];
	char hash[OCRE_SHA256_SIZE] = "";

	tmp_write("small", "abc", 3);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_sha256_file(tmp_path("small"), hash));
	TEST_ASSERT_EQUAL_STRING("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", hash);

	/* It is read in several parts */

	memset(data, 'a', sizeof(data));
	tmp_write("large", data, sizeof(data));
	TEST_ASSERT_EQUAL_INT(0, ocre_util_sha256_file(tmp_path("large"), hash));
	TEST_ASSERT_EQUAL_STRING("556ac82f23f64d2f41b3fb3b9a171791364021aa95c0af6df9e2b5e1d88c8038", hash);
}

static void test_sha256_file_errors(void)
{
	char hash[OCRE_SHA256_SIZE] = "";

	tmp_write("empty", "", 0);
	tmp_write("file", "abc", 3);
	tmp_mkdir("directory");

	TEST_ASSERT_LESS_THAN_INT(0, ocre_util_sha256_file(NULL, hash));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_util_sha256_file(tmp_path("file"), NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_util_sha256_file(tmp_path("missing"), hash));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_util_sha256_file(tmp_path("empty"), hash));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_util_sha256_file(tmp_path("directory"), hash));

	fail_alloc_start(1);
	const int rc = ocre_util_sha256_file(tmp_path("file"), hash);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_LESS_THAN_INT(0, rc);

	/* Nothing was written */

	TEST_ASSERT_EQUAL_STRING("", hash);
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
	RUN_TEST(test_create_directory);
	RUN_TEST(test_rm_rf_tree);
	RUN_TEST(test_rm_rf_deep_tree);
	RUN_TEST(test_rm_rf_directory_that_stays);
	RUN_TEST(test_rm_rf_file);
	RUN_TEST(test_rm_rf_errors);
	RUN_TEST(test_rm_rf_does_not_follow_links);
	RUN_TEST(test_rm_rf_without_memory);
	RUN_TEST(test_sha256_file);
	RUN_TEST(test_sha256_file_errors);
	RUN_TEST(test_remove_container_directory);
	RUN_TEST(test_remove_container_directory_with_leftovers);
	RUN_TEST(test_remove_container_directory_errors);
	return UNITY_END();
}
