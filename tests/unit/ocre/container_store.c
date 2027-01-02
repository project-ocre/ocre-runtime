/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The containers that are kept in the working directory */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "container_store.h"
#include "util/string_array.h"

#include "fail_alloc.h"
#include "files.h"

static struct ocre_container_config config;
static char **ids;
static bool fail_fsync, fail_rename;

/* Only what is on the disk can get the name of the settings */
static bool written;

/* On Linux, the new name is only on the disk when its directory is */
static bool renamed;
static int synced_directories;

int __real_fsync(int fd);
int __real_rename(const char *old, const char *new);
struct dirent *__real_readdir(DIR *dir);

/* The next calls work, and then the disk has an error. Negative if it has none. */
static int entries_before_error = -1;

struct dirent *__wrap_readdir(DIR *dir)
{
	if (!entries_before_error) {
		errno = EIO;
		return NULL;
	}

	entries_before_error -= entries_before_error > 0;

	return __real_readdir(dir);
}

int __wrap_fsync(int fd)
{
	if (fail_fsync) {
		errno = ENOSPC;
		return -1;
	}

	struct stat st;

	if (!fstat(fd, &st) && S_ISDIR(st.st_mode)) {
		synced_directories += renamed;
	} else {
		written = true;
	}

	return __real_fsync(fd);
}

int __wrap_rename(const char *old, const char *new)
{
	TEST_ASSERT_TRUE(written);

	if (fail_rename) {
		errno = EIO;
		return -1;
	}

	renamed = true;

	return __real_rename(old, new);
}

void setUp(void)
{
	/* First, because tearDown() also runs if the directory cannot be created */

	memset(&config, 0, sizeof(config));
	ids = NULL;
	tmp_dir_create();
	fail_fsync = false;
	fail_rename = false;
	written = false;
	renamed = false;
	synced_directories = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_container_config_clear(&config);
	ocre_util_string_array_free(ids);
	tmp_dir_remove();
}

static int write_config(const char *id, char *image)
{
	const struct ocre_container_config new_config = {.image = image, .argv = (char *[]){"one", "two", NULL}};

	return ocre_container_store_write_config(tmp_path(id), &new_config);
}

/* Check the file of write_config() */
static void assert_written(const char *path, const char *image)
{
	char expected[64], data[64];
	const size_t len = snprintf(expected, sizeof(expected), "image=%s%carg=one%carg=two", image, '\0', '\0');

	const size_t size = tmp_read(path, data, sizeof(data));

	/* There is one more zero byte at the end */

	TEST_ASSERT_EQUAL_INT(len + 1, size);
	TEST_ASSERT_EQUAL_MEMORY(expected, data, size);
}

static void test_write(void)
{
	struct stat st;
	const int fds = count_open_fds();

	tmp_mkdir("c");
	TEST_ASSERT_EQUAL_INT(0, write_config("c", "a.wasm"));
	TEST_ASSERT_FALSE(tmp_exists("c/.config"));
#ifdef O_DIRECTORY /* On Zephyr, a directory cannot be opened */
	TEST_ASSERT_EQUAL_INT(1, synced_directories);
#endif

	/* It can have secrets */

	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("c/config"), &st));
#ifndef __ZEPHYR__ /* It has no users, and no permissions */
	TEST_ASSERT_EQUAL_HEX(0600, st.st_mode & 0777);
#endif

	assert_written("c/config", "a.wasm");
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_failed_write(void)
{
	const int fds = count_open_fds();

	tmp_mkdir("c");

	for (int i = 0; i < 2; i++) {
		/* The first time, there is no container yet. Then there is an old one, which must not change. */

		fail_fsync = true;
		TEST_ASSERT_EQUAL_INT(-1, write_config("c", "new.wasm"));
		TEST_ASSERT_EQUAL_INT(ENOSPC, errno);
		TEST_ASSERT_FALSE(tmp_exists("c/.config"));
		TEST_ASSERT_EQUAL(i == 1, tmp_exists("c/config"));
		fail_fsync = false;

		fail_rename = true;
		TEST_ASSERT_EQUAL_INT(-1, write_config("c", "new.wasm"));
		TEST_ASSERT_EQUAL_INT(EIO, errno);
		TEST_ASSERT_FALSE(tmp_exists("c/.config"));
		TEST_ASSERT_EQUAL(i == 1, tmp_exists("c/config"));
		fail_rename = false;

		if (!i) {
			TEST_ASSERT_EQUAL_INT(0, write_config("c", "old.wasm"));
		}
	}

	assert_written("c/config", "old.wasm");

	TEST_ASSERT_EQUAL_INT(-1, write_config("missing", "a.wasm"));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static int read_config(const char *id)
{
	ocre_container_config_clear(&config);

	return ocre_container_store_read_config(tmp_path(id), &config);
}

static void test_read(void)
{
	bool failed = true;
	const int fds = count_open_fds();

	tmp_mkdir("c");
	TEST_ASSERT_EQUAL_INT(0, write_config("c", "a.wasm"));

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		const int rc = read_config("c");
		const int error = errno;
		failed = fail_alloc_stop();

		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		if (failed) {
			TEST_ASSERT_EQUAL_INT(ENOMEM, error);
		}
	}

	TEST_ASSERT_EQUAL_STRING("a.wasm", config.image);
	TEST_ASSERT_EQUAL_STRING("two", config.argv[1]);
	TEST_ASSERT_NULL(config.argv[2]);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_invalid_config(void)
{
	static const char *const invalid[] = {"", "arg=a", "image=a\0detached=x", "image=a\0image=b"};
	static const size_t sizes[] = {0, 5, 18, 15};

	tmp_mkdir("c");

	for (int i = 0; i < 4; i++) {
		tmp_write("c/config", invalid[i], sizes[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, read_config("c"), invalid[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(EINVAL, errno, invalid[i]);
	}

	TEST_ASSERT_EQUAL_INT(-1, read_config("missing"));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

/* Zephyr does not know when a file was changed. So there, all of them have the same time. */
static void set_time(const char *path, const struct timespec times[2])
{
#ifndef __ZEPHYR__ /* It cannot change the times of a file, and littlefs has none */
	TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, tmp_path(path), times, 0));
#endif
}

/* The first one is the oldest, but if step is 0, all of them have the same time */
static void create_containers(const char *const names[4], int step)
{
	for (int i = 0; i < 4; i++) {
		char path[16];
		const struct timespec times[2] = {{0}, {.tv_sec = 1000 + step * (i / 2), .tv_nsec = step * i}};

		tmp_mkdir(names[i]);
		TEST_ASSERT_EQUAL_INT(0, write_config(names[i], "a.wasm"));
		snprintf(path, sizeof(path), "%s/config", names[i]);
		set_time(path, times);
	}
}

static void test_list(void)
{
	static const char *const names[] = {"m", "z", "a", "k"};
#ifdef __ZEPHYR__
	static const char *const sorted[] = {"a", "k", "m", "z"};
#else
	static const char *const *const sorted = names;
#endif

	TEST_ASSERT_EQUAL_INT(0, ocre_container_store_list(tmp_dir, &ids));
	TEST_ASSERT_NOT_NULL(ids);
	TEST_ASSERT_NULL(ids[0]);
	ocre_util_string_array_free(ids);

	create_containers(names, 1);

	/* These are not containers */

	tmp_mkdir("creating");
	tmp_mkdir(".removed-0");
	tmp_write(".removed-0/config", "image=a", 7);
	tmp_write("file", "", 0);

	TEST_ASSERT_EQUAL_INT(4, ocre_container_store_list(tmp_dir, &ids));
	TEST_ASSERT_EQUAL_STRING_ARRAY(sorted, ids, 4);
	TEST_ASSERT_NULL(ids[4]);
}

/* For example, it belongs to another user. The tests can be root, who can read everything. */
static void test_list_with_unreadable(void)
{
	static const char *const names[] = {"unreadable", "a"};

	tmp_mkdir("a");
	TEST_ASSERT_EQUAL_INT(0, write_config("a", "a.wasm"));
	tmp_mkdir("unreadable");

	if (tmp_symlink("config", "unreadable/config")) {
		TEST_ASSERT_EQUAL_INT(2, ocre_container_store_list(tmp_dir, &ids));
		TEST_ASSERT_EQUAL_STRING_ARRAY(names, ids, 2);
	}
}

static void test_list_without_times(void)
{
	static const char *const names[] = {"m", "z", "a", "k"};
	static const char *const sorted[] = {"a", "k", "m", "z"};

	create_containers(names, 0);

	TEST_ASSERT_EQUAL_INT(4, ocre_container_store_list(tmp_dir, &ids));
	TEST_ASSERT_EQUAL_STRING_ARRAY(sorted, ids, 4);
}

/* A part of the list would look as if the other containers did not exist. Then what they use could be removed. */
static void test_list_with_a_read_error(void)
{
	static const char *const names[] = {"m", "z", "a", "k"};

	create_containers(names, 0);

	int calls = 0;

	/* After each number of calls, until there is no error anymore. Only some systems also have "." and "..". */

	for (bool failed = true; failed; calls++) {
		entries_before_error = calls;

		const int count = ocre_container_store_list(tmp_dir, &ids);
		const int error = errno;

		failed = count < 0;
		entries_before_error = -1;

		if (failed) {
			TEST_ASSERT_EQUAL_INT(EIO, error);
			TEST_ASSERT_NULL(ids);
		} else {
			TEST_ASSERT_EQUAL_INT(4, count);
		}
	}

	/* It failed before each of the containers and before the end of the directory, and then it worked */

	TEST_ASSERT_GREATER_OR_EQUAL_INT(6, calls);
}

static void test_list_of_nothing(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_store_list(tmp_path("missing"), &ids));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
	TEST_ASSERT_NULL(ids);
}

static void test_restart(void)
{
	bool failed = true;

	tmp_mkdir("c");
	TEST_ASSERT_EQUAL_INT(0, ocre_container_store_get_restart(tmp_path("c")));

	/* It is fine if nothing changes */

	for (int restart = 0; restart < 2; restart++) {
		for (int i = 0; i < 2; i++) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_store_set_restart(tmp_path("c"), restart));
			TEST_ASSERT_EQUAL_INT(restart, ocre_container_store_get_restart(tmp_path("c")));
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_store_set_restart(tmp_path("c"), false));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_store_get_restart(tmp_path("c")));

	/* An error is not the same as "no" */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_store_set_restart(tmp_path("missing"), true));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
	tmp_write("file", "", 0);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_store_get_restart(tmp_path("file")));
	TEST_ASSERT_EQUAL_INT(ENOTDIR, errno);

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		const int set = ocre_container_store_set_restart(tmp_path("c"), true);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, set);

		fail_alloc_start(i);
		const int get = ocre_container_store_get_restart(tmp_path("c"));
		TEST_ASSERT_EQUAL_INT(fail_alloc_stop() ? -1 : 1, get);
	}
}

static void test_no_memory(void)
{
	bool failed = true;
	const int fds = count_open_fds();

	tmp_mkdir("a");
	tmp_mkdir("b");

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		const int rc = write_config("a", "a.wasm");
		const int error = errno;
		failed = fail_alloc_stop();

		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_EQUAL(!failed, tmp_exists("a/config"));
		if (failed) {
			TEST_ASSERT_EQUAL_INT(ENOMEM, error);
		}
	}

	TEST_ASSERT_EQUAL_INT(0, write_config("b", "a.wasm"));
	failed = true;

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		const int count = ocre_container_store_list(tmp_dir, &ids);
		const int error = errno;
		failed = fail_alloc_stop();

		/* opendir() also needs memory */

		TEST_ASSERT_EQUAL_INT(failed ? -1 : 2, count);
		if (failed) {
			TEST_ASSERT_EQUAL_INT(ENOMEM, error);
			TEST_ASSERT_NULL(ids);
		}
	}

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_write);
	RUN_TEST(test_failed_write);
	RUN_TEST(test_read);
	RUN_TEST(test_invalid_config);
	RUN_TEST(test_list);
	RUN_TEST(test_list_with_unreadable);
	RUN_TEST(test_list_without_times);
	RUN_TEST(test_list_with_a_read_error);
	RUN_TEST(test_list_of_nothing);
	RUN_TEST(test_restart);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
