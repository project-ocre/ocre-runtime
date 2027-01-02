/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Helpers of the Ocre Library, and ocre_is_valid_name() */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/common.h>
#include <ocre/platform/at.h>
#include <ocre/platform/lstat.h>

#include "container_directory.h"
#include "util/directory.h"
#include "util/rm_rf.h"
#include "util/string_array.h"

#include "fail_alloc.h"
#include "files.h"
#include "skipped.h"

static void reset_wrappers(void);

static bool all_can_be_removed; /* On the boards, the code under test also cleans up after each test */

void setUp(void)
{
	all_can_be_removed = true;
	tmp_dir_create();
	reset_wrappers();
}

void tearDown(void)
{
	fail_alloc_stop();
	reset_wrappers();
	all_can_be_removed = true;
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
static const char *fail_remove; /* The name of a directory that cannot be removed, or NULL */
static const char *fail_look;	/* The same, but nobody knows if it is a directory, because there is no memory */
static int open_directories;
static int max_open_directories;

/* When somebody else replaces "tree/a" by a link to "outside" */
static enum {
	SWAP_NEVER,
	SWAP_BEFORE_OPEN,
	SWAP_WHILE_OPEN,
	SWAP_ROOT
} swap;

/* When somebody else removes "tree/back" first, and then has another directory with this name */
static enum {
	BACK_NEVER,
	BACK_AT_REMOVE,
	BACK_AT_OPEN,
	BACK_AFTER_LOOK,
	BACK_AFTER_FILE,
	BACK_AS_FILE,
	BACK_AT_ONCE
} comes_back;

static bool root_comes_back; /* Somebody else removes the root first, and then has another directory with this name */

static int taken_names; /* How many times somebody else takes the new name of the directory "moved" */

int __real_rmdir(const char *path);
DIR *__real_fdopendir(int fd);
int __real_closedir(DIR *dir);
int __real_fstatat(int dir, const char *name, struct stat *st, int flags);
int __real_unlinkat(int dir, const char *name, int flags);
int __real_renameat(int dir, const char *name, int new_dir, const char *new_name);

static void swap_directory(void)
{
	char from[PATH_MAX];

	swap = SWAP_NEVER;
	snprintf(from, sizeof(from), "%s", tmp_path("tree/a"));
	TEST_ASSERT_EQUAL_INT(0, rename(from, tmp_path("moved")));
	TEST_ASSERT_TRUE(tmp_symlink("../outside", "tree/a"));
}

int __wrap_rmdir(const char *path)
{
	const int rc = __real_rmdir(path);

	/* It is not empty, so it is opened next */

	if (rc && swap == SWAP_ROOT) {
		swap = SWAP_NEVER;
		TEST_ASSERT_EQUAL_INT(ENOTEMPTY, errno);
		TEST_ASSERT_EQUAL_INT(0, rename(path, tmp_path("moved")));
		TEST_ASSERT_TRUE(tmp_symlink("outside", "tree"));
	}

	if (root_comes_back) {
		root_comes_back = false;
		TEST_ASSERT_EQUAL_INT(0, rc);
		tmp_mkdir("tree");
		tmp_write("tree/new", "x", 1);
		errno = ENOENT;
		return -1;
	}

	return rc;
}

DIR *__wrap_fdopendir(int fd)
{
	if (comes_back == BACK_AT_OPEN) {
		comes_back = BACK_NEVER;
		tmp_mkdir("tree/back");
		tmp_write("tree/back/file", "x", 1);
	}

	DIR *dir = __real_fdopendir(fd);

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

int __wrap_fstatat(int dir, const char *name, struct stat *st, int flags)
{
	if (fail_look && !strcmp(name, fail_look)) {
		errno = ENOMEM;
		return -1;
	}

	const int rc = __real_fstatat(dir, name, st, flags);

	if (swap == SWAP_BEFORE_OPEN && !strcmp(name, "a")) {
		swap_directory();
	}

	/* It is not there when somebody looks */

	if (comes_back == BACK_AFTER_LOOK && !strcmp(name, "back")) {
		comes_back = BACK_NEVER;
		errno = ENOENT;
		return -1;
	}

	/* Or it is still a file */

	if (comes_back == BACK_AFTER_FILE && !strcmp(name, "back")) {
		comes_back = BACK_AS_FILE;
		st->st_mode = S_IFREG | 0644;
	}

	return rc;
}

int __wrap_unlinkat(int dir, const char *name, int flags)
{
	struct stat st, opened;

	if (all_can_be_removed) {
		return __real_unlinkat(dir, name, flags);
	}

	if (swap == SWAP_WHILE_OPEN && !strcmp(name, "file")) {
		swap_directory();
	}

	/* On Linux, a directory can also be removed while it is open. Other systems refuse it. There are more numbers
	 * here than the test ever opens. Zephyr has no inode numbers, so it finds nothing there.
	 */

	fail_alloc_pause(true);
	const bool has_directory = (flags & AT_REMOVEDIR) && !__real_fstatat(dir, name, &st, 0);
	fail_alloc_pause(false);

	for (int fd = 0; has_directory && fd < 256; fd++) {
		if (!fstat(fd, &opened) && opened.st_dev == st.st_dev && opened.st_ino == st.st_ino) {
			removed_while_open++;
		}
	}

	if (fail_remove && !strcmp(name, fail_remove)) {
		errno = EACCES;
		return -1;
	}

	/* Somebody else was faster */

	if (!strcmp(name, "gone")) {
		TEST_ASSERT_EQUAL_INT(0, __real_unlinkat(dir, name, flags));
		errno = ENOENT;
		return -1;
	}

	/* The file system is damaged: the name is there, but not the file */

	if (!strcmp(name, "ghost")) {
		errno = ENOENT;
		return -1;
	}

	/* But now it is a directory */

	if (!strcmp(name, "back") && comes_back == BACK_AS_FILE) {
		TEST_ASSERT_EQUAL_INT(0, flags);
		comes_back = BACK_NEVER;
	}

	/* This one was gone, but there is another one that is already empty */

	if (!strcmp(name, "back") && comes_back == BACK_AT_ONCE) {
		comes_back = BACK_NEVER;
		errno = ENOENT;
		return -1;
	}

	/* Somebody else removes this directory first. Later, its name is there again. */

	if (!strcmp(name, "back") && comes_back == BACK_AT_REMOVE) {
		const int rc = __real_unlinkat(dir, name, flags);

		if (!rc) {
			comes_back = BACK_AT_OPEN;
			errno = ENOENT;
			return -1;
		}

		return rc;
	}

	return __real_unlinkat(dir, name, flags);
}

int __wrap_renameat(int dir, const char *name, int new_dir, const char *new_name)
{
	if (fail_remove && !strcmp(name, fail_remove)) {
		errno = EACCES;
		return -1;
	}

	/* Somebody else takes the same name just before */

	if (taken_names && !strcmp(name, "moved")) {
		char path[64];

		taken_names--;
		snprintf(path, sizeof(path), "tree/%s", new_name);
		tmp_mkdir(path);
		snprintf(path, sizeof(path), "tree/%s/file", new_name);
		tmp_write(path, "x", 1);
	}

	return __real_renameat(dir, name, new_dir, new_name);
}

static void reset_wrappers(void)
{
	all_can_be_removed = false;
	removed_while_open = 0;
	fail_remove = NULL;
	fail_look = NULL;
	open_directories = 0;
	max_open_directories = 0;
	swap = SWAP_NEVER;
	comes_back = BACK_NEVER;
	taken_names = 0;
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

#ifndef __ZEPHYR__
/* The path of the last directory is longer than any path can be. Only openat() and mkdirat() can reach it. On the
 * boards these two also need the complete path, so the last directory is the one with the longest path.
 */
static void test_rm_rf_long_path(void)
{
	char name[201] = {0};

	memset(name, 'n', sizeof(name) - 1);
	tmp_mkdir("tree");

	int dir = open(tmp_path("tree"), O_RDONLY | O_DIRECTORY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, dir);

	/* The first name is one that is also used while it is removed */

	for (int i = 0; i < 2 * PATH_MAX / 200; i++) {
		const char *next = i ? name : "0";

#ifdef OCRE_TEST_BOARD_DIRECTORY
		if (mkdirat(dir, next, 0755)) {
			TEST_ASSERT_EQUAL_INT(ENAMETOOLONG, errno);
			TEST_ASSERT_GREATER_THAN_INT(0, i);
			break;
		}
#else
		TEST_ASSERT_EQUAL_INT(0, mkdirat(dir, next, 0755));
#endif

		const int next_dir = openat(dir, next, O_RDONLY | O_DIRECTORY);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, next_dir);
		close(dir);
		dir = next_dir;

		const int file = openat(dir, "file", O_WRONLY | O_CREAT, 0644);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, file);
		close(file);
	}

	close(dir);

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}
#else
/* There, the longest path is the one of the system calls that do not use the path of a directory */
static void test_rm_rf_long_path(void)
{
	char path[3 * PATH_MAX];

	tmp_mkdir("tree");
	snprintf(path, sizeof(path), "%s", tmp_path("tree"));

	while (strlen(path) < 2 * PATH_MAX) {
		size_t len = strlen(path);

		path[len++] = '/';
		memset(path + len, 'n', 200);
		path[len + 200] = '\0';
		TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
		strcat(path, "/file");

		const int file = open(path, O_WRONLY | O_CREAT, 0644);

		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, file);
		close(file);
		path[len + 200] = '\0';
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}
#endif

/* Look for a name in a directory and in the ones below it. count is how many other entries there are. */
static bool find_name(const char *path, const char *name, int *count)
{
	bool found = false;
	const struct dirent *entry;

	DIR *dir = opendir(path);
	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir))) {
		char next[PATH_MAX];

		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		found = found || !strcmp(entry->d_name, name);
		*count += strcmp(entry->d_name, name) != 0;
		TEST_ASSERT_LESS_THAN_INT(sizeof(next), snprintf(next, sizeof(next), "%s/%s", path, entry->d_name));

		struct stat st;

		if (!ocre_platform_lstat(next, &st) && S_ISDIR(st.st_mode)) {
			found = find_name(next, name, count) || found;
		}
	}

	__real_closedir(dir); /* It was not counted */

	return found;
}

/* Everything else is still removed */
static void test_rm_rf_directory_that_stays(void)
{
	/* Where b and c are, their content could only be removed with a longer path. So it stays, and also what they
	 * are in.
	 */

	static const struct {
		const char *name;
		int others;
	} stays[] = {{"a", 0}, {"b", 3}, {"d", 0}, {"c", 2}};

	for (size_t i = 0; i < sizeof(stays) / sizeof(stays[0]); i++) {
		int others = 0;

		create_tree();
		tmp_mkdir("tree/a/z");
		tmp_write("tree/a/z/file", "x", 1);

		fail_remove = stays[i].name;
		const int rc = ocre_util_rm_rf(tmp_path("tree"));
		const int error = errno;
		fail_remove = NULL;

		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, stays[i].name);
		TEST_ASSERT_EQUAL_INT(EACCES, error);
		TEST_ASSERT_EQUAL_INT(0, open_directories);
		TEST_ASSERT_TRUE_MESSAGE(find_name(tmp_path("tree"), stays[i].name, &others), stays[i].name);
		TEST_ASSERT_EQUAL_INT_MESSAGE(stays[i].others, others, stays[i].name);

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

#ifndef __ZEPHYR__
/* A container can create links in its filesystem. Never remove what is outside of it. */
static void test_rm_rf_does_not_follow_links(void)
{
	tmp_mkdir("outside");
	tmp_write("outside/file", "x", 1);
	tmp_mkdir("tree");
	TEST_ASSERT_TRUE(tmp_symlink("../outside", "tree/to-directory"));
	TEST_ASSERT_TRUE(tmp_symlink(tmp_path("outside/file"), "tree/to-file"));
	TEST_ASSERT_TRUE(tmp_symlink("missing", "tree/dangling"));
	TEST_ASSERT_TRUE(tmp_symlink("outside", "link"));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("link")));
	TEST_ASSERT_FALSE(tmp_exists("link"));

	TEST_ASSERT_TRUE(tmp_exists("outside/file"));
}
#else
SKIPPED_TEST(test_rm_rf_does_not_follow_links, "Zephyr has no symbolic links")
#endif

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* The same if a directory becomes a link after Ocre has looked at it. It does not matter if this is an error. */
static void test_rm_rf_directory_becomes_link(void)
{
	for (int when = SWAP_BEFORE_OPEN; when <= SWAP_WHILE_OPEN; when++) {
		tmp_mkdir("outside");
		tmp_write("outside/file", "x", 1);
		tmp_mkdir("outside/directory");
		tmp_write("outside/directory/file", "x", 1);
		tmp_mkdir("tree");
		tmp_mkdir("tree/a");
		tmp_write("tree/a/file", "x", 1);
		tmp_mkdir("tree/a/directory");
		tmp_write("tree/a/directory/file", "x", 1);

		swap = when;
		(void)ocre_util_rm_rf(tmp_path("tree"));
		TEST_ASSERT_EQUAL_INT(SWAP_NEVER, swap);
		TEST_ASSERT_EQUAL_INT(0, open_directories);

		TEST_ASSERT_TRUE(tmp_exists("outside/file"));
		TEST_ASSERT_TRUE(tmp_exists("outside/directory/file"));

		/* What was open is still the same directory */

		TEST_ASSERT_EQUAL_INT(when == SWAP_BEFORE_OPEN, tmp_exists("moved/file"));

		if (tmp_exists("tree")) {
			TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("moved")));
		TEST_ASSERT_TRUE(tmp_exists("outside/file"));
		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("outside")));
	}
}
#else
SKIPPED_TEST(test_rm_rf_directory_becomes_link, "Zephyr has no symbolic links, and this is still open for NuttX")
#endif

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* The same with the directory that has to be removed */
static void test_rm_rf_root_becomes_link(void)
{
	tmp_mkdir("outside");
	tmp_write("outside/file", "x", 1);
	tmp_mkdir("tree");
	tmp_write("tree/file", "x", 1);
	swap = SWAP_ROOT;
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(SWAP_NEVER, swap);
	TEST_ASSERT_TRUE(tmp_exists("outside/file"));
	TEST_ASSERT_TRUE(tmp_exists("moved/file"));
}
#else
SKIPPED_TEST(test_rm_rf_root_becomes_link, "Zephyr has no symbolic links, and this is still open for NuttX")
#endif

/* What somebody else has removed is not the reason why something stays */
static void test_rm_rf_with_somebody_else(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/a");
	tmp_write("tree/a/gone", "x", 1);
	fail_remove = "a";
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(EACCES, errno);
	TEST_ASSERT_TRUE(tmp_exists("tree/a"));
}

/* It removes each file first, but not the directory yet. Everything will be gone, so this is not an error. */
static void test_rm_rf_with_somebody_faster(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/a");
	tmp_write("tree/a/gone", "x", 1);
	tmp_write("tree/gone", "x", 1);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

/* Both move directories to the root, and give them the same names. So a name that was removed can be there again. */
static void test_rm_rf_with_name_that_comes_back(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/back");
	tmp_write("tree/back/file", "x", 1);
	comes_back = BACK_AT_REMOVE;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(BACK_NEVER, comes_back);
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

static void test_rm_rf_with_name_that_is_a_directory_now(void)
{
	for (int when = BACK_AFTER_LOOK; when <= BACK_AFTER_FILE; when++) {
		tmp_mkdir("tree");
		tmp_mkdir("tree/back");
		tmp_write("tree/back/file", "x", 1);
		comes_back = when;
		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
		TEST_ASSERT_EQUAL_INT(BACK_NEVER, comes_back);
		TEST_ASSERT_FALSE(tmp_exists("tree"));
	}
}

static void test_rm_rf_with_name_of_another_directory(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/back");
	comes_back = BACK_AT_ONCE;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(BACK_NEVER, comes_back);
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

static void test_rm_rf_with_root_that_comes_back(void)
{
	tmp_mkdir("tree");
	root_comes_back = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(root_comes_back);
	TEST_ASSERT_TRUE(tmp_exists("tree/new"));
}

static void test_rm_rf_with_names_that_are_taken(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/a");
	tmp_mkdir("tree/a/moved");
	tmp_write("tree/a/moved/file", "x", 1);
	taken_names = 3;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(0, taken_names);
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

/* The limit of 100 is for one directory, and not for all of them together */
static void test_rm_rf_with_somebody_faster_in_many_directories(void)
{
	char path[64];

	tmp_mkdir("tree");

	for (int i = 0; i < 120; i++) {
		snprintf(path, sizeof(path), "tree/%d", i);
		tmp_mkdir(path);
		snprintf(path, sizeof(path), "tree/%d/gone", i);
		tmp_write(path, "x", 1);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_FALSE(tmp_exists("tree"));
}

static void test_rm_rf_does_not_try_forever(void)
{
	tmp_mkdir("tree");
	tmp_mkdir("tree/a");
	tmp_write("tree/a/ghost", "x", 1);
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(tmp_path("tree")));
	TEST_ASSERT_EQUAL_INT(ENOTEMPTY, errno);

	tmp_mkdir("tree2");
	tmp_write("tree2/ghost", "x", 1);
	TEST_ASSERT_EQUAL_INT(-1, ocre_util_rm_rf(tmp_path("tree2")));
	TEST_ASSERT_EQUAL_INT(ENOTEMPTY, errno);
}

/* On the boards, this function needs memory. Then the reason is not that the directory is not empty. */
static void test_rm_rf_without_memory_to_look(void)
{
	/* In the directory itself, and in one of its directories */

	static const char *const names[] = {"a", "b"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		create_tree();
		fail_look = names[i];

		const int rc = ocre_util_rm_rf(tmp_path("tree"));
		const int error = errno;

		fail_look = NULL;
		TEST_ASSERT_EQUAL_INT(-1, rc);
		TEST_ASSERT_EQUAL_INT_MESSAGE(ENOMEM, error, names[i]);
		TEST_ASSERT_TRUE(tmp_exists("tree"));
		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
	}
}

static void test_rm_rf_without_memory(void)
{
	int failures = 0;
	int fds = count_open_fds();

	create_tree();

	for (int n = 1;; n++) {
		fail_alloc_start(n);
		int result = ocre_util_rm_rf(tmp_path("tree"));
		const int error = errno;

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT(0, result);
			TEST_ASSERT_GREATER_THAN_INT(3, n);
			break;
		}

		TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

		/* If something else could still be removed, it was tried again */

		if (result) {
			TEST_ASSERT_EQUAL_INT(ENOMEM, error);
			TEST_ASSERT_TRUE(tmp_exists("tree"));
			failures++;
			TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_path("tree")));
		}

		TEST_ASSERT_FALSE(tmp_exists("tree"));
		create_tree();
	}

	TEST_ASSERT_GREATER_THAN_INT(0, failures);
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

static void test_remove_container_directory_with_files_that_stay(void)
{
	create_tree();
	fail_remove = "d";
	const int rc = ocre_container_directory_remove(tmp_path("tree"));
	fail_remove = NULL;

	TEST_ASSERT_EQUAL_INT(1, rc);
	TEST_ASSERT_FALSE(tmp_exists("tree"));
	TEST_ASSERT_TRUE(tmp_exists(".removed-0/d"));
	TEST_ASSERT_FALSE(tmp_exists(".removed-0/a"));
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
	RUN_TEST(test_rm_rf_long_path);
	RUN_TEST(test_rm_rf_directory_that_stays);
	RUN_TEST(test_rm_rf_file);
	RUN_TEST(test_rm_rf_errors);
	RUN_TEST(test_rm_rf_does_not_follow_links);
	RUN_TEST(test_rm_rf_directory_becomes_link);
	RUN_TEST(test_rm_rf_root_becomes_link);
	RUN_TEST(test_rm_rf_with_somebody_else);
	RUN_TEST(test_rm_rf_with_somebody_faster);
	RUN_TEST(test_rm_rf_with_name_that_comes_back);
	RUN_TEST(test_rm_rf_with_name_that_is_a_directory_now);
	RUN_TEST(test_rm_rf_with_name_of_another_directory);
	RUN_TEST(test_rm_rf_with_root_that_comes_back);
	RUN_TEST(test_rm_rf_with_names_that_are_taken);
	RUN_TEST(test_rm_rf_with_somebody_faster_in_many_directories);
	RUN_TEST(test_rm_rf_does_not_try_forever);
	RUN_TEST(test_rm_rf_without_memory_to_look);
	RUN_TEST(test_rm_rf_without_memory);
	RUN_TEST(test_remove_container_directory);
	RUN_TEST(test_remove_container_directory_with_leftovers);
	RUN_TEST(test_remove_container_directory_with_files_that_stay);
	RUN_TEST(test_remove_container_directory_errors);
	return UNITY_END();
}
