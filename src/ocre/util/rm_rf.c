/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef __linux__
#define _GNU_SOURCE
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>

#include <ocre/platform/at.h>
#include <ocre/platform/lstat.h>

#include "rm_rf.h"

/* How many times in a row somebody else can be faster, before this gives up */
#define MAX_FASTER 100

/* A container can create a tree that is deeper than the longest path of the system. And some systems can only read a
 * few directories at the same time. So only the root and one directory in it are open, and only one of them is read:
 * what is in this one is moved to the root first.
 *
 * A container can also create symbolic links. Everything here is a name in a directory that is open, and not a path. So
 * nothing outside of the root is removed, also if somebody replaces a directory by a link at the same time.
 */
struct removal {
	int root;
	unsigned int number; /* For the next name in the root */
	unsigned int faster; /* How many times in a row somebody else has removed everything first */
	int error;	     /* The first one, as in errno */

	/* The names of what has to stay in the root, because it could not be removed. Usually, there is nothing. */
	char **kept;
	size_t kept_count;
};

static void set_error(struct removal *removal, int error)
{
	/* What somebody else has removed at the same time is not an error. The caller must not take it for the reason,
	 * because then it would look as if nothing was there.
	 */

	if (!removal->error && error != ENOENT) {
		removal->error = error;
	}
}

static bool is_not_empty(int error)
{
	return error == ENOTEMPTY || error == EEXIST;
}

/* Call this after a directory was not empty, and then this number of its entries was removed. Returns true if it makes
 * sense to try to remove the directory again. The error is the one of the last time. With ENOENT, the directory was
 * gone, but there is another one with the same name.
 */
static bool is_progress(struct removal *removal, size_t count, int error)
{
	if (count) {
		removal->faster = 0;
		return true;
	}

	/* Somebody else can remove the same tree at the same time. Then there was something, but it is gone without an
	 * error. A damaged file system could say this forever.
	 */

	return (is_not_empty(error) || error == ENOENT) && !removal->error && ++removal->faster < MAX_FASTER;
}

static bool is_directory(int dir, const char *name)
{
	struct stat st;

	return !fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode);
}

/* Read a directory from the beginning. Returns NULL if this is not possible. */
static DIR *open_stream(struct removal *removal, int dir)
{
	/* The stream closes its file descriptor, and dir is still needed */

	const int fd = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR *stream = fd < 0 ? NULL : fdopendir(fd);

	if (!stream) {
		set_error(removal, errno);

		if (fd >= 0) {
			close(fd);
		}
	}

	return stream;
}

/* Get the next entry, without "." and "..". Returns its name, to be freed, or NULL at the end. */
static char *read_entry(struct removal *removal, DIR *stream)
{
	const struct dirent *entry;

	do {
		errno = 0;
		entry = readdir(stream);
	} while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));

	if (!entry) {
		set_error(removal, errno);
		return NULL;
	}

	char *name = strdup(entry->d_name);
	if (!name) {
		set_error(removal, ENOMEM);
	}

	return name;
}

/* Give a directory a short name in the root. Returns false if this is not possible. */
static bool move_to_root(struct removal *removal, int dir, const char *name)
{
	char new_name[2 * sizeof(removal->number) + 1];
	struct stat st;
	int error = 0;

	for (int i = 0; i < MAX_FASTER; i++) {
		/* The container can have used the same names */

		do {
			snprintf(new_name, sizeof(new_name), "%x", removal->number++);
		} while (!fstatat(removal->root, new_name, &st, AT_SYMLINK_NOFOLLOW));

		if (!renameat(dir, name, removal->root, new_name)) {
			return true;
		}

		error = errno;

		/* Somebody else who removes the same tree uses the same names, and can have taken this one just now */

		if (!is_not_empty(error)) {
			break;
		}
	}

	set_error(removal, error);

	return false;
}

/* Remove the files of a directory in the root, and move its directories out of it. Returns how many entries are gone.
 */
static size_t empty_directory(struct removal *removal, const char *name)
{
	char *entry;
	size_t count = 0;

	/* A link that somebody has put in its place is not opened */

	const int dir = openat(removal->root, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dir < 0) {
		set_error(removal, errno);
		return 0;
	}

	DIR *stream = open_stream(removal, dir);

	while (stream && (entry = read_entry(removal, stream))) {
		struct stat st;

		/* An empty directory does not have to be moved */

		if (fstatat(dir, entry, &st, AT_SYMLINK_NOFOLLOW)) {
			set_error(removal, errno);
		} else if (S_ISDIR(st.st_mode)) {
			count += !unlinkat(dir, entry, AT_REMOVEDIR) || move_to_root(removal, dir, entry);
		} else if (!unlinkat(dir, entry, 0)) {
			count++;
		} else {
			set_error(removal, errno);
		}

		free(entry);
	}

	if (stream) {
		closedir(stream);
	}

	close(dir);

	return count;
}

/* Returns false if it stays. If somebody else has removed it, it does not. */
static bool remove_directory(struct removal *removal, const char *name)
{
	/* Some file systems leave out entries while others are removed, so there can be more */

	while (unlinkat(removal->root, name, AT_REMOVEDIR)) {
		const int error = errno;

		/* The name can come back, for another directory. So it must not be one of those that stay. */

		if (error == ENOENT && !is_directory(removal->root, name)) {
			break;
		}

		if (!is_progress(removal, empty_directory(removal, name), error)) {
			set_error(removal, error);
			return false;
		}
	}

	removal->faster = 0;

	return true;
}

static bool is_kept(const struct removal *removal, const char *name)
{
	for (size_t i = 0; i < removal->kept_count; i++) {
		if (!strcmp(removal->kept[i], name)) {
			return true;
		}
	}

	return false;
}

/* Remove the files in the root, until there is a directory. Returns its name, to be freed, or NULL if there is none. */
static char *find_directory(struct removal *removal, size_t *count)
{
	char *entry;

	DIR *stream = open_stream(removal, removal->root);
	if (!stream) {
		return NULL;
	}

	while ((entry = read_entry(removal, stream))) {
		struct stat st;

		if (fstatat(removal->root, entry, &st, AT_SYMLINK_NOFOLLOW)) {
			set_error(removal, errno);
		} else if (S_ISDIR(st.st_mode)) {
			if (!is_kept(removal, entry)) {
				break;
			}
		} else if (!unlinkat(removal->root, entry, 0)) {
			(*count)++;
		} else {
			const int error = errno;

			/* If it was gone, a directory can have its name now. Then the next call finds it. */

			if (error != EISDIR && !is_directory(removal->root, entry)) {
				set_error(removal, error);
			}
		}

		free(entry);
	}

	closedir(stream);

	return entry;
}

/* Returns false if this is not possible. Then the name is freed. */
static bool keep(struct removal *removal, char *name)
{
	char **kept = realloc(removal->kept, (removal->kept_count + 1) * sizeof(char *));
	if (!kept) {
		set_error(removal, ENOMEM);
		free(name);
		return false;
	}

	removal->kept = kept;
	removal->kept[removal->kept_count++] = name;

	return true;
}

/* Remove what is in the root. Returns how many entries are gone. */
static size_t empty_root(struct removal *removal, const char *path)
{
	char *name;
	size_t count = 0;

	removal->root = openat(AT_FDCWD, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (removal->root < 0) {
		set_error(removal, errno);
		return 0;
	}

	while ((name = find_directory(removal, &count))) {
		if (remove_directory(removal, name)) {
			count++;
			free(name);
		} else if (!keep(removal, name)) {
			break;
		}
	}

	close(removal->root);

	return count;
}

int ocre_util_rm_rf(const char *path)
{
	struct stat st;
	struct removal removal = {0};

	if (!path) {
		errno = EINVAL;
		return -1;
	}

	if (ocre_platform_lstat(path, &st)) {
		return -1;
	}

	if (!S_ISDIR(st.st_mode)) {
		return unlink(path);
	}

	int rc;

	while ((rc = rmdir(path))) {
		const int error = errno;

		/* Another process has done it at the same time. Something else can have this name now. */

		if (error == ENOENT) {
			rc = 0;
			break;
		}

		if (!is_progress(&removal, empty_root(&removal, path), error)) {
			set_error(&removal, error);
			break;
		}
	}

	for (size_t i = 0; i < removal.kept_count; i++) {
		free(removal.kept[i]);
	}

	free(removal.kept);

	/* Or just now */

	if (rc && ocre_platform_lstat(path, &st) && errno == ENOENT) {
		return 0;
	}

	if (rc) {
		errno = removal.error ? removal.error : ENOTEMPTY;
	}

	return rc;
}
