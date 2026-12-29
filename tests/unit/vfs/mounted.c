/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <unity.h>

#include "fail_alloc.h"
#include "mounted.h"

struct ocre_vfs *mounted_vfs;

bool mounted_create(const char *device)
{
	char text[256];

	struct ocre_error error = {0};

	TEST_ASSERT_NULL(mounted_vfs);
	snprintf(text, sizeof(text), MOUNTED_PATH "=%s", device);
	mounted_vfs = ocre_vfs_create((const char *[]){text, NULL}, NULL, NULL, &error);

	/* If it is refused, the user has to know why. The number of the error alone is not enough. */

	TEST_ASSERT_EQUAL_MESSAGE(mounted_vfs != NULL, error.code == OCRE_ERROR_NONE, device);
	TEST_ASSERT_TRUE_MESSAGE(!error.text || strncmp(error.text, "Cannot mount", 12), error.text);
	ocre_error_clear(&error);

	if (mounted_vfs) {
		ocre_vfs_start(mounted_vfs);
	}

	return mounted_vfs;
}

void mounted_create_no_memory(const char *device)
{
	for (int n = 1;; n++) {
		fail_alloc_start(n);

		const bool created = mounted_create(device);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_TRUE_MESSAGE(created, device);
			return;
		}

		TEST_ASSERT_FALSE_MESSAGE(created, device);
	}
}

void mounted_destroy(void)
{
	ocre_vfs_destroy(mounted_vfs);
	mounted_vfs = NULL;
}

static const struct ocre_vfs_mount *find(void)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(mounted_vfs, MOUNTED_PATH, &mount, &relative));

	return mount;
}

int mounted_open_path(const char *path, int flags, bool nonblock, struct ocre_vfs_file **file)
{
	return ocre_vfs_open(mounted_vfs, find(), path, flags, nonblock, NULL, file);
}

int mounted_open(int flags, bool nonblock, struct ocre_vfs_file **file)
{
	return mounted_open_path("", flags, nonblock, file);
}

int mounted_readdir(const char *path, unsigned int index, char *name, size_t size)
{
	return ocre_vfs_readdir(mounted_vfs, find(), path, index, name, size);
}

struct ocre_vfs_file *mounted_file(int flags, bool nonblock)
{
	struct ocre_vfs_file *file = NULL;

	TEST_ASSERT_EQUAL_INT(0, mounted_open(flags, nonblock, &file));

	return file;
}

int mounted_stat(const char *path, struct ocre_vfs_stat *st)
{
	return ocre_vfs_path_stat(mounted_vfs, find(), path, st);
}

bool mounted_fits(const char *protocol, const char *word)
{
	const char *const words[] = {word, NULL};
	const struct ocre_vfs_need need = {.name = "test", .path = MOUNTED_PATH, .protocol = protocol, .words = words};

	return ocre_vfs_check(mounted_vfs, &need, NULL) == OCRE_VFS_FITS;
}

void mounted_expect(struct ocre_vfs_file *file, const char *text)
{
	char buffer[64] = "";

	TEST_ASSERT_EQUAL_INT_MESSAGE(strlen(text), ocre_vfs_read(file, buffer, sizeof(buffer) - 1, 0, true, NULL),
				      text);
	TEST_ASSERT_EQUAL_STRING(text, buffer);
}

int mounted_write(struct ocre_vfs_file *file, const char *text)
{
	return (int)ocre_vfs_write(file, text, strlen(text), 0, true, NULL);
}
