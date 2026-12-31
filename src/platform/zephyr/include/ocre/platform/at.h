/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_AT_H
#define OCRE_PLATFORM_AT_H

/**
 * @file
 * @brief openat() and the other functions of POSIX for names in a directory that is open
 *
 * Zephyr does not have them yet. Some of its headers already declare a part of them, so here are the same names. As
 * soon as Zephyr has them all, this only has to include the headers, and at.c can be removed.
 *
 * They are only good enough for Ocre: a directory that is open is only a path, and each function adds the name to it.
 * So they are not safe if somebody else moves or replaces the directory in the meantime. But on Zephyr, there is only
 * one program, and there are no symbolic links.
 */

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/* Different from all the flags of open(), which does not get these */

#ifndef O_DIRECTORY
/** As in POSIX: only open it if it is a directory */
#define O_DIRECTORY 0x10000
#endif

#ifndef O_NOFOLLOW
/** As in POSIX. There are no symbolic links, so this changes nothing. */
#define O_NOFOLLOW 0x20000
#endif

#ifndef O_CLOEXEC
/** As in POSIX. There is only one program, so this changes nothing. */
#define O_CLOEXEC 0x40000
#endif

#ifndef AT_FDCWD
/** As in POSIX: the name is a path, and not in a directory that is open */
#define AT_FDCWD -2
#endif

#ifndef AT_SYMLINK_NOFOLLOW
/** For fstatat(), as in POSIX. There are no symbolic links, so this changes nothing. */
#define AT_SYMLINK_NOFOLLOW 0x0002
#endif

#ifndef AT_REMOVEDIR
/** For unlinkat(), as in POSIX: remove a directory, and not a file */
#define AT_REMOVEDIR 0x0008
#endif

/** As in POSIX, but only for directories, with O_DIRECTORY */
int openat(int dir, const char *name, int flags, ...);

/** As in POSIX. The file descriptor is already closed after this, because the stream does not need it. */
DIR *fdopendir(int fd);

/** As in POSIX */
int fstatat(int dir, const char *restrict name, struct stat *restrict st, int flags);

/** As in POSIX */
int unlinkat(int dir, const char *name, int flags);

/** As in POSIX */
int renameat(int dir, const char *name, int new_dir, const char *new_name);

#endif /* OCRE_PLATFORM_AT_H */
