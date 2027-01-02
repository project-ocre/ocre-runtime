/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#ifndef OCRE_TEST_BOARD_DIRECTORY
#include <ftw.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "fail_alloc.h"
#include "files.h"

#ifdef OCRE_TEST_BOARD_DIRECTORY
#include <ocre/platform/lstat.h>

#include "../../../src/ocre/util/rm_rf.h"
#endif

#ifdef __ZEPHYR__
#include <zephyr/sys/fdtable.h>
#endif

#define PATHS	8
#define MATCHES 8
#define MAX_FDS 256 /* More than a board has */

char tmp_dir[64];

#ifdef OCRE_TEST_BOARD_DIRECTORY

/* The firmware of tests/system/unit.c. Nobody else uses this directory, but after a crash it can still be there. */

void tmp_dir_create(void)
{
	struct stat st;

	strcpy(tmp_dir, OCRE_TEST_BOARD_DIRECTORY "/tmp");
	TEST_ASSERT_TRUE(stat(tmp_dir, &st) || !ocre_util_rm_rf(tmp_dir));
	TEST_ASSERT_EQUAL_INT(0, mkdir(tmp_dir, 0755));
}

void tmp_dir_remove(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(tmp_dir));
}

bool tmp_symlink(const char *target, const char *name)
{
#ifdef __ZEPHYR__
	return false;
#else
	TEST_ASSERT_EQUAL_INT(0, symlink(target, tmp_path(name)));

	return true;
#endif
}

bool tmp_exists(const char *name)
{
	struct stat st;

	return ocre_platform_lstat(tmp_path(name), &st) == 0;
}

int count_open_fds(void)
{
	int count = 0;

	for (int fd = 0; fd < MAX_FDS; fd++) {
#ifdef __ZEPHYR__
		/* fstat() does not tell there if the file is closed or has another problem */

		errno = 0;
		zvfs_get_fd_obj(fd, NULL, 0);
		count += errno != EBADF;
#else
		struct stat st;

		/* Whatever fstat() says about a socket or a pipe, it is open */

		count += !fstat(fd, &st) || errno != EBADF;
#endif
	}

	return count;
}

#else

void tmp_dir_create(void)
{
	strcpy(tmp_dir, "/tmp/ocre-unit-XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(tmp_dir));
}

static int remove_entry(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
	return remove(path);
}

void tmp_dir_remove(void)
{
	TEST_ASSERT_EQUAL_INT(0, nftw(tmp_dir, remove_entry, 16, FTW_DEPTH | FTW_PHYS));
}

bool tmp_symlink(const char *target, const char *name)
{
	TEST_ASSERT_EQUAL_INT(0, symlink(target, tmp_path(name)));

	return true;
}

bool tmp_exists(const char *name)
{
	struct stat st;

	return lstat(tmp_path(name), &st) == 0;
}

char *read_repository_file(const char *path, size_t *size)
{
	struct stat st;
	char full_path[512];

	snprintf(full_path, sizeof(full_path), "%s/%s", OCRE_TEST_ROOT, path);

	const int fd = open(full_path, O_RDONLY);

	TEST_ASSERT_TRUE_MESSAGE(fd >= 0 && !fstat(fd, &st), full_path);

	char *data = malloc((size_t)st.st_size + 1);

	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_TRUE_MESSAGE(read(fd, data, (size_t)st.st_size) == st.st_size, full_path);
	data[st.st_size] = '\0';
	close(fd);

	if (size) {
		*size = (size_t)st.st_size;
	}

	return data;
}

int count_open_fds(void)
{
	int count = 0;

	DIR *d = opendir("/proc/self/fd");
	TEST_ASSERT_NOT_NULL(d);

	while (readdir(d)) {
		count++;
	}

	closedir(d);

	return count;
}

#endif /* OCRE_TEST_BOARD_DIRECTORY */

const char *tmp_path(const char *name)
{
	static OCRE_TEST_THREAD_LOCAL char paths[PATHS][256];
	static OCRE_TEST_THREAD_LOCAL int next = 0;

	char *path = paths[next++ % PATHS];
	snprintf(path, sizeof(paths[0]), "%s/%s", tmp_dir, name);

	return path;
}

void tmp_write(const char *name, const void *data, size_t size)
{
	/* On Zephyr, fopen() does not work for a file */

	const int fd = open(tmp_path(name), O_WRONLY | O_CREAT | O_TRUNC, 0666);

	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, fd, name);
	TEST_ASSERT_TRUE_MESSAGE(write(fd, data, size) == (ssize_t)size, name);
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

size_t tmp_read(const char *name, void *data, size_t size)
{
	size_t done = 0;
	ssize_t len = 1;
	const int fd = open(tmp_path(name), O_RDONLY);

	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, fd, name);

	while (done < size && len > 0) {
		len = read(fd, (char *)data + done, size - done);
		TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, len, name);
		done += (size_t)len;
	}

	TEST_ASSERT_EQUAL_INT(0, close(fd));

	return done;
}

void tmp_mkdir(const char *name)
{
	TEST_ASSERT_EQUAL_INT(0, mkdir(tmp_path(name), 0755));
}

char *tmp_read_all(const char *name, size_t *size)
{
	struct stat st;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, stat(tmp_path(name), &st), name);

	char *data = malloc((size_t)st.st_size + 1);

	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_EQUAL_size_t((size_t)st.st_size, tmp_read(name, data, (size_t)st.st_size));
	data[st.st_size] = '\0';

	if (size) {
		*size = (size_t)st.st_size;
	}

	return data;
}

void tmp_append(const char *name, const void *data, size_t size)
{
	const int fd = open(tmp_path(name), O_WRONLY | O_APPEND);

	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, fd, name);
	TEST_ASSERT_TRUE_MESSAGE(write(fd, data, size) == (ssize_t)size, name);
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

void tmp_change(const char *name)
{
	size_t size;
	char *data = tmp_read_all(name, &size);

	TEST_ASSERT_GREATER_THAN_size_t(0, size);
	data[0] ^= 1;
	tmp_write(name, data, size);
	free(data);
}

void tmp_unlink(const char *name)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, unlink(tmp_path(name)), name);
}

int tmp_for_each(const char *pattern, void (*call)(const char *name))
{
	const char *star = strchr(pattern, '*');
	const char *start = star;
	const char *end = star + 1;

	while (start > pattern && start[-1] != '/') {
		start--;
	}

	const size_t start_len = (size_t)(star - start);
	const size_t end_len = strcspn(end, "/");
	char names[MATCHES][80];
	char path[256];
	int count = 0;
	const struct dirent *entry;

	/* The function can change the directory, so find all of them before */

	snprintf(path, sizeof(path), "%.*s", (int)(start - pattern), pattern);

	DIR *directory = opendir(tmp_path(path));

	TEST_ASSERT_NOT_NULL_MESSAGE(directory, pattern);

	while ((entry = readdir(directory))) {
		const size_t len = strlen(entry->d_name);

		if (entry->d_name[0] != '.' && len >= start_len + end_len &&
		    !strncmp(entry->d_name, start, start_len) &&
		    !strncmp(entry->d_name + len - end_len, end, end_len)) {
			TEST_ASSERT_LESS_THAN_INT(MATCHES, count);
			TEST_ASSERT_LESS_THAN_size_t(sizeof(names[0]), len);
			strcpy(names[count++], entry->d_name);
		}
	}

	closedir(directory);

	for (int i = 0; i < count; i++) {
		snprintf(path, sizeof(path), "%.*s%s%s", (int)(start - pattern), pattern, names[i], end + end_len);
		call(path);
	}

	return count;
}

void tmp_copy(const char *from, const char *to)
{
	char names[2][200];
	struct stat st;
	const struct dirent *entry;
	DIR *directory = opendir(tmp_path(from));

	TEST_ASSERT_NOT_NULL_MESSAGE(directory, from);
	tmp_mkdir(to);

	while ((entry = readdir(directory))) {
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		snprintf(names[0], sizeof(names[0]), "%s/%s", from, entry->d_name);
		snprintf(names[1], sizeof(names[1]), "%s/%s", to, entry->d_name);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, stat(tmp_path(names[0]), &st), names[0]);

		if (S_ISDIR(st.st_mode)) {
			tmp_copy(names[0], names[1]);
		} else {
			size_t size;
			char *data = tmp_read_all(names[0], &size);

			tmp_write(names[1], data, size);
			free(data);
		}
	}

	closedir(directory);
}
