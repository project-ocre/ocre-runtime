/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/fdtable.h>

#include <ocre/platform/at.h>

/* What a file descriptor for a directory is here: only its path. Check at.h. */

static int directory_close(void *obj)
{
	free(obj);

	return 0;
}

static int directory_ioctl(void *obj, unsigned int request, va_list args)
{
	(void)obj;
	(void)request;
	(void)args;

	errno = EOPNOTSUPP;

	return -1;
}

static const struct fd_op_vtable directory_vtable = {
	.close = directory_close,
	.ioctl = directory_ioctl,
};

/* Returns the path for a name in a directory, to be freed, or NULL with errno */
static char *build_path(int dir, const char *name)
{
	const char *parent = "";

	if (dir != AT_FDCWD && name[0] != '/') {
		parent = zvfs_get_fd_obj(dir, &directory_vtable, ENOTDIR);
		if (!parent) {
			return NULL;
		}
	}

	/* The directory itself */

	if (*parent && !strcmp(name, ".")) {
		name = "";
	}

	const size_t size = strlen(parent) + strlen(name) + sizeof("/");

	char *path = malloc(size);
	if (path) {
		snprintf(path, size, "%s%s%s", parent, *parent && *name ? "/" : "", name);
	} else {
		errno = ENOMEM;
	}

	return path;
}

int openat(int dir, const char *name, int flags, ...)
{
	int fd = -1;
	struct stat st;

	if (!(flags & O_DIRECTORY)) {
		errno = ENOTSUP;
		return -1;
	}

	char *path = build_path(dir, name);

	if (path && !stat(path, &st)) {
		if (S_ISDIR(st.st_mode)) {
			fd = zvfs_reserve_fd();
		} else {
			errno = ENOTDIR;
		}
	}

	if (fd < 0) {
		free(path);
		return -1;
	}

	zvfs_finalize_fd(fd, path, &directory_vtable);

	return fd;
}

DIR *fdopendir(int fd)
{
	const char *path = zvfs_get_fd_obj(fd, &directory_vtable, ENOTDIR);
	DIR *stream = path ? opendir(path) : NULL;

	if (stream) {
		close(fd);
	}

	return stream;
}

int fstatat(int dir, const char *restrict name, struct stat *restrict st, int flags)
{
	(void)flags;

	char *path = build_path(dir, name);
	const int rc = path ? stat(path, st) : -1;

	free(path);

	return rc;
}

int unlinkat(int dir, const char *name, int flags)
{
	char *path = build_path(dir, name);
	const int rc = path ? (flags & AT_REMOVEDIR ? rmdir(path) : unlink(path)) : -1;

	free(path);

	return rc;
}

int renameat(int dir, const char *name, int new_dir, const char *new_name)
{
	char *path = build_path(dir, name);
	char *new_path = path ? build_path(new_dir, new_name) : NULL;
	const int rc = new_path ? rename(path, new_path) : -1;

	free(new_path);
	free(path);

	return rc;
}
