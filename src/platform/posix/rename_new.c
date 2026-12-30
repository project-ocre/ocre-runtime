/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef __linux__
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

#include <ocre/platform/lstat.h>
#include <ocre/platform/rename.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif

int ocre_platform_rename_new(const char *path, const char *new_path)
{
	struct stat st;

#ifdef SYS_renameat2
	/* Not all the C libraries have the function. Some file systems do not have this flag. */

	if (!syscall(SYS_renameat2, AT_FDCWD, path, AT_FDCWD, new_path, RENAME_NOREPLACE)) {
		return 0;
	}

	if (errno != EINVAL && errno != ENOSYS) {
		return -1;
	}
#endif

	/* Without other processes, the caller makes sure that nobody else does this at the same time */

	if (!ocre_platform_lstat(new_path, &st)) {
		errno = EEXIST;
		return -1;
	}

	return rename(path, new_path);
}
