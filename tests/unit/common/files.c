/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "files.h"

#define PATHS 8

char tmp_dir[64];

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

const char *tmp_path(const char *name)
{
	static __thread char paths[PATHS][256];
	static __thread int next = 0;

	char *path = paths[next++ % PATHS];
	snprintf(path, sizeof(paths[0]), "%s/%s", tmp_dir, name);

	return path;
}

void tmp_write(const char *name, const void *data, size_t size)
{
	FILE *f = fopen(tmp_path(name), "wb");
	TEST_ASSERT_NOT_NULL(f);
	TEST_ASSERT_EQUAL_size_t(size, fwrite(data, 1, size, f));
	TEST_ASSERT_EQUAL_INT(0, fclose(f));
}

void tmp_mkdir(const char *name)
{
	TEST_ASSERT_EQUAL_INT(0, mkdir(tmp_path(name), 0755));
}

bool tmp_exists(const char *name)
{
	struct stat st;

	return lstat(tmp_path(name), &st) == 0;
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
