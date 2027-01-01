/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "directory.h"
#include "file.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

/* Returns when it is on the disk */
static int write_file(const char *path, const void *data, size_t len)
{
	/* The settings can have secrets in the environment variables */

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) {
		return -1;
	}

	const ssize_t written = write(fd, data, len);

	int ret = written != (ssize_t)len || fsync(fd) ? -1 : 0;
	if (written >= 0 && written != (ssize_t)len) {
		errno = ENOSPC;
	}

	const int error = errno;

	close(fd);
	errno = error;

	return ret;
}

/* On Linux, a new or a removed file is only on the disk after this. NuttX also takes this path. It is not an error if
 * the system does not need it, or cannot do it.
 */
void ocre_util_sync_directory(const char *dir)
{
#ifdef O_DIRECTORY
	int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (fd >= 0) {
		(void)fsync(fd);
		close(fd);
	}
#else
	(void)dir;
#endif
}

int ocre_util_replace_file(const char *dir, const char *name, const void *data, size_t len)
{
	int ret = -1;

	/* Replace the file at once, so there is never half of it, even if the power is lost */

	char *path = ocre_util_path("%s/%s", dir, name);
	char *new_path = ocre_util_path("%s/.%s", dir, name);

	if (path && new_path) {
		ret = write_file(new_path, data, len) || rename(new_path, path) ? -1 : 0;
	} else {
		errno = ENOMEM;
	}

	const int error = errno;

	if (!ret) {
		ocre_util_sync_directory(dir);
	} else if (new_path) {
		/* The disk can be full */

		unlink(new_path);
	}

	free(new_path);
	free(path);
	errno = error;

	return ret;
}

char *ocre_util_read_file(const char *path, size_t *len)
{
	struct stat st;
	char *data = NULL;

	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return NULL;
	}

	/* Some systems can read a directory too, for example NuttX */

	if (!fstat(fd, &st)) {
		if (S_ISDIR(st.st_mode)) {
			errno = EISDIR;
		} else if (!(data = malloc(st.st_size + 1))) {
			errno = ENOMEM;
		}
	}

	if (data) {
		/* On Zephyr, pread() only works for shared memory. For files, fs_read() has no offset. */

		const ssize_t count = read(fd, data, st.st_size);

		if (count != st.st_size) {
			errno = count < 0 ? errno : EIO;
			free(data);
			data = NULL;
		}

		*len = st.st_size;

		if (data) {
			data[st.st_size] = '\0';
		}
	}

	const int error = errno;

	close(fd);
	errno = error;

	return data;
}
