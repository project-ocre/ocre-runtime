/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "pid_file.h"

static int pid_fd = -1;
static const char *pid_path = NULL;

/* Check if the file that we have locked is still the one in the path */
static bool is_current(const char *path)
{
	struct stat ours, current;

	return !fstat(pid_fd, &ours) && !lstat(path, &current) && ours.st_dev == current.st_dev &&
	       ours.st_ino == current.st_ino;
}

int ocred_pid_file_acquire(const char *path)
{
again:
	/* Never follow a symbolic link, because the file is truncated */

	pid_fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
	if (pid_fd < 0) {
		fprintf(stderr, "Failed to open PID file '%s': %s\n", path, strerror(errno));
		return -1;
	}

	struct flock lock = {
		.l_type = F_WRLCK,
		.l_whence = SEEK_SET,
		.l_start = 0,
		.l_len = 0,
	};

	if (fcntl(pid_fd, F_SETLK, &lock) < 0) {
		if (errno == EACCES || errno == EAGAIN) {
			fprintf(stderr, "PID file '%s' is in use by another daemon\n", path);
		} else {
			fprintf(stderr, "Failed to lock PID file '%s': %s\n", path, strerror(errno));
		}
		goto error;
	}

	/* Another daemon could have removed it after we opened it. Then the lock does not protect anything. */

	if (!is_current(path)) {
		close(pid_fd);
		goto again;
	}

	if (ftruncate(pid_fd, 0) < 0) {
		fprintf(stderr, "Failed to truncate PID file '%s': %s\n", path, strerror(errno));
		goto error;
	}

	if (dprintf(pid_fd, "%ld\n", (long)getpid()) < 0) {
		fprintf(stderr, "Failed to write PID file '%s': %s\n", path, strerror(errno));
		goto error;
	}

	pid_path = path;

	return 0;

error:
	close(pid_fd);
	pid_fd = -1;

	return -1;
}

void ocred_pid_file_release(void)
{
	if (pid_fd < 0) {
		return;
	}

	/* Remove it before releasing the lock, so we never remove the file of another daemon */

	unlink(pid_path);
	close(pid_fd);

	pid_fd = -1;
	pid_path = NULL;
}
