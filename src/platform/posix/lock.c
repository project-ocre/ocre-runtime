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
#include <string.h>
#include <unistd.h>
#include <sys/file.h>

#include <ocre/platform/lock.h>

#define LOCK_FILE "/.lock"

int ocre_platform_lock_directory(const char *path, bool shared)
{
	int fd;
	int saved_errno;
	char *lock_path = malloc(strlen(path) + strlen(LOCK_FILE) + 1);

	if (!lock_path) {
		return -1;
	}

	sprintf(lock_path, "%s" LOCK_FILE, path);

	/* Also for writing, which Linux does not need: flock() of NuttX refuses an exclusive lock without it (EBADF) */

	fd = open(lock_path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	saved_errno = errno;
	free(lock_path);

	if (fd < 0) {
		errno = saved_errno;
		return -1;
	}

	/* flock() locks belong to the open file, so a second open of the same directory conflicts, even in this process
	 */

	if (flock(fd, (shared ? LOCK_SH : LOCK_EX) | LOCK_NB)) {
		saved_errno = errno == EWOULDBLOCK ? EBUSY : errno;
		close(fd);
		errno = saved_errno;
		return -1;
	}

	return fd;
}

void ocre_platform_unlock_directory(int handle)
{
	if (handle >= 0) {
		close(handle);
	}
}
