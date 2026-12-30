/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>

#include <ocre/platform/lstat.h>

/* A container can create a tree that is deeper than the longest path of the system. And some systems only have a few
 * open directories for the whole device. So no path here has more than two names after the root, and only one directory
 * is open at a time: what is below that is moved to the root first.
 */
struct removal {
	const char *root;
	unsigned int number; /* For the next name in the root */
	int error;	     /* The first one, as in errno */

	/* What has to stay in the root, because it could not be removed. Usually, there is nothing. */
	char **kept;
	size_t kept_count;
};

static void set_error(struct removal *removal, int error)
{
	removal->error = removal->error ? removal->error : error;
}

/* Returns the path, to be freed, or NULL if there is no memory */
static char *build_path(struct removal *removal, const char *dir, const char *name)
{
	const size_t size = strlen(dir) + strlen(name) + sizeof("/");

	char *path = malloc(size);
	if (path) {
		snprintf(path, size, "%s/%s", dir, name);
	} else {
		set_error(removal, ENOMEM);
	}

	return path;
}

/* Get the next entry, without "." and "..". Returns its path, to be freed, or NULL at the end. */
static char *read_entry(struct removal *removal, DIR *dir, const char *path)
{
	const struct dirent *entry;

	while ((entry = readdir(dir))) {
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
			return build_path(removal, path, entry->d_name);
		}
	}

	return NULL;
}

static bool is_directory(const char *path)
{
	struct stat st;

	return !ocre_platform_lstat(path, &st) && S_ISDIR(st.st_mode);
}

/* Give a directory a short name in the root. Returns false if this is not possible. */
static bool move_to_root(struct removal *removal, const char *path)
{
	char name[2 * sizeof(removal->number) + 1];
	struct stat st;

	/* The container can have used the same names */

	for (;;) {
		snprintf(name, sizeof(name), "%x", removal->number++);

		char *target = build_path(removal, removal->root, name);
		if (!target) {
			return false;
		}

		if (!ocre_platform_lstat(target, &st)) {
			free(target);
			continue;
		}

		const bool moved = !rename(path, target);
		if (!moved) {
			set_error(removal, errno);
		}

		free(target);

		return moved;
	}
}

/* Remove the files of a directory in the root, and move its directories out of it. Returns how many entries are gone.
 */
static size_t empty_directory(struct removal *removal, const char *path)
{
	char *entry;
	size_t count = 0;

	DIR *dir = opendir(path);
	if (!dir) {
		set_error(removal, errno);
		return 0;
	}

	while ((entry = read_entry(removal, dir, path))) {
		/* An empty one does not have to be moved */

		if (is_directory(entry)) {
			count += !rmdir(entry) || move_to_root(removal, entry);
		} else if (!unlink(entry)) {
			count++;
		} else {
			set_error(removal, errno);
		}

		free(entry);
	}

	closedir(dir);

	return count;
}

/* Returns false if it stays */
static bool remove_directory(struct removal *removal, const char *path)
{
	/* Some file systems leave out entries while others are removed, so there can be more */

	while (rmdir(path)) {
		const int error = errno;

		if (!empty_directory(removal, path)) {
			set_error(removal, error);
			return false;
		}
	}

	return true;
}

static bool is_kept(const struct removal *removal, const char *path)
{
	for (size_t i = 0; i < removal->kept_count; i++) {
		if (!strcmp(removal->kept[i], path)) {
			return true;
		}
	}

	return false;
}

/* Remove the files in the root, until there is a directory. Returns its path, to be freed, or NULL if there is none. */
static char *find_directory(struct removal *removal, size_t *count)
{
	char *entry;

	DIR *dir = opendir(removal->root);
	if (!dir) {
		set_error(removal, errno);
		return NULL;
	}

	while ((entry = read_entry(removal, dir, removal->root))) {
		if (is_directory(entry)) {
			if (!is_kept(removal, entry)) {
				break;
			}
		} else if (!unlink(entry)) {
			(*count)++;
		} else {
			set_error(removal, errno);
		}

		free(entry);
	}

	closedir(dir);

	return entry;
}

/* Returns false if this is not possible. Then the path is freed. */
static bool keep(struct removal *removal, char *path)
{
	char **kept = realloc(removal->kept, (removal->kept_count + 1) * sizeof(char *));
	if (!kept) {
		set_error(removal, ENOMEM);
		free(path);
		return false;
	}

	removal->kept = kept;
	removal->kept[removal->kept_count++] = path;

	return true;
}

/* Remove what is in the root. Returns how many entries are gone. */
static size_t empty_root(struct removal *removal)
{
	char *path;
	size_t count = 0;

	while ((path = find_directory(removal, &count))) {
		if (remove_directory(removal, path)) {
			count++;
			free(path);
		} else if (!keep(removal, path)) {
			break;
		}
	}

	return count;
}

int ocre_util_rm_rf(const char *path)
{
	struct stat st;
	struct removal removal = {.root = path};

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

		if (!empty_root(&removal)) {
			set_error(&removal, error);
			break;
		}
	}

	for (size_t i = 0; i < removal.kept_count; i++) {
		free(removal.kept[i]);
	}

	free(removal.kept);

	/* Another process can have done it at the same time */

	if (rc && ocre_platform_lstat(path, &st) && errno == ENOENT) {
		return 0;
	}

	if (rc) {
		errno = removal.error;
	}

	return rc;
}
