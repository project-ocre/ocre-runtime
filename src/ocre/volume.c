/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/common.h>
#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/rename.h>

#include "util/directory.h"
#include "util/rm_rf.h"
#include "util/string_array.h"
#include "container_files.h"
#include "volume.h"

LOG_MODULE_REGISTER(volume, CONFIG_OCRE_LOG_LEVEL);

bool ocre_volume_is_in_mounts(char *const *mounts, const char *name)
{
	const size_t len = strlen(name);

	for (; mounts && *mounts; mounts++) {
		if (!strncmp(*mounts, name, len) && (*mounts)[len] == ':') {
			return true;
		}
	}

	return false;
}

/* Get the path of a volume, or of the directory with all of them if name is NULL */
static char *get_path(const char *workdir, const char *name, struct ocre_error *error)
{
	char *path = ocre_util_path("%s/" OCRE_VOLUMES_DIR "%s%s", workdir, name ? "/" : "", name ? name : "");
	if (!path) {
		LOG_ERR("Failed to allocate memory for volume path");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return path;
}

static bool is_directory(const char *path)
{
	struct stat st;

	return !stat(path, &st) && S_ISDIR(st.st_mode);
}

int ocre_volume_list(const char *workdir, void (*callback)(void *arg, const char *name), void *arg,
		     struct ocre_error *error)
{
	int ret = 0;
	const struct dirent *entry;

	char *path = get_path(workdir, NULL, error);
	if (!path) {
		return -1;
	}

	/* It is only created with the first volume */

	DIR *d = opendir(path);
	if (!d && errno != ENOENT) {
		const int saved_errno = errno;

		LOG_ERR("Failed to open directory '%s': errno=%d", path, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open directory '%s': %s", path,
			       strerror(saved_errno));
		ret = -1;
	}

	free(path);

	while (d && !ret && (errno = 0, entry = readdir(d))) {
		if (!ocre_is_valid_name(entry->d_name)) {
			continue;
		}

		path = get_path(workdir, entry->d_name, error);
		if (!path) {
			ret = -1;
		} else if (is_directory(path)) {
			callback(arg, entry->d_name);
		}

		free(path);
	}

	if (d && !ret && errno) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the volumes: %s", strerror(errno));
		ret = -1;
	}

	if (d) {
		closedir(d);
	}

	return ret;
}

static bool is_empty(const char *path)
{
	const struct dirent *entry;
	DIR *d = opendir(path);

	if (!d) {
		return errno == ENOENT;
	}

	do {
		errno = 0;
		entry = readdir(d);
	} while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));

	/* If it cannot be read, nobody knows what is there */

	const bool empty = !entry && !errno;

	closedir(d);

	return empty;
}

bool ocre_volume_is_empty(const char *workdir, const char *name)
{
	char *path = get_path(workdir, name, NULL);
	const bool empty = path && is_empty(path);

	free(path);

	return empty;
}

/* While the files of the image are moved into the volume NAME, they are in ".=NAME". A name has no '='. */
#define FILLING_PREFIX ".="

/* Move one entry of a directory into another one. Returns 0, or negative with errno. */
static int move_entry(const char *from, const char *to, const char *name)
{
	char *source = ocre_util_path("%s/%s", from, name);
	char *target = source ? ocre_util_path("%s/%s", to, name) : NULL;
	const int ret = target ? ocre_platform_rename_new(source, target) : -1;
	const int saved_errno = target ? errno : ENOMEM;

	free(target);
	free(source);
	errno = saved_errno;

	return ret;
}

/* Remove an entry that somebody else has put into the volume in the meantime, because theirs stays */
static void remove_entry(const char *directory, const char *name)
{
	char *path = ocre_util_path("%s/%s", directory, name);

	if (!path || ocre_util_rm_rf(path)) {
		LOG_WRN("Failed to remove '%s' in '%s'", name, directory);
	}

	free(path);
}

/* Move all the entries once, and add them to the list. What somebody else has put there in the meantime stays. Returns
 * how many were moved, or negative with errno. */
static int move_entries(const char *from, const char *to, char ***moved)
{
	int ret = 0;
	DIR *d = opendir(from);

	/* Somebody else, who did the same, has already finished */

	if (!d) {
		return errno == ENOENT ? 0 : -1;
	}

	while (ret >= 0) {
		errno = 0;

		const struct dirent *entry = readdir(d);

		if (!entry) {
			ret = errno ? -1 : ret;
			break;
		}

		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		if (move_entry(from, to, entry->d_name)) {
			if (errno == EEXIST) {
				remove_entry(from, entry->d_name);
			} else if (errno != ENOENT) {
				ret = -1;
			}
		} else if (ocre_util_string_array_append(moved, entry->d_name)) {
			(void)move_entry(to, from, entry->d_name);
			errno = ENOMEM;
			ret = -1;
		} else {
			ret++;
		}
	}

	const int saved_errno = errno;

	closedir(d);
	errno = saved_errno;

	return ret;
}

/* Move everything into a directory that exists, or nothing if this fails */
static int move_files(const char *from, const char *to, struct ocre_error *error)
{
	char **moved = NULL;
	int rc;

	/* Some file systems leave out entries while others are removed, so there can be more */

	do {
		rc = move_entries(from, to, &moved);
	} while (rc > 0);

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to fill '%s': %s", to, strerror(errno));

		/* With only a part of the files, the volume would not be empty, and nobody would fill it again */

		for (char *const *name = moved; name && *name; name++) {
			if (move_entry(to, from, *name)) {
				LOG_ERR("Failed to move '%s' out of '%s': errno=%d", *name, to, errno);
			}
		}
	}

	ocre_util_string_array_free(moved);

	return rc;
}

/* Fill a volume that exists. A container could already use its directory, so it has to stay the same one. The files are
 * in hidden. Without it, this only moves what was left when the power was lost, or helps somebody who does it now. */
static int fill(const char *path, const char *hidden, struct ocre_error *error)
{
	const char *name = strrchr(path, '/') + 1;
	char *filling = ocre_util_path("%.*s" FILLING_PREFIX "%s", (int)(name - path), path, name);
	const char *from = filling;
	int ret = -1;

	if (!filling) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		from = hidden;
	} else {
		/* Another container could do the same at this moment, and what both have is the same */

		if (hidden && ocre_platform_rename_new(hidden, filling)) {
			from = hidden;
		}

		ret = move_files(from, path, error);
	}

	if (from && from == filling && (!ret || !hidden)) {
		/* It is empty now, except if this has failed for a volume that already has a part of the files. Then
		 * the next one continues. Never remove files here: somebody else can use the directory again. */

		(void)rmdir(from);
	} else if (from) {
		(void)ocre_util_rm_rf(from);
	}

	free(filling);

	return ret;
}

/* Copy the files into a directory that nobody can use, because the name of a volume cannot begin with a '.' */
static int create_with_files(const char *path, const char *hidden, const struct ocre_image_files *files,
			     const char *source, bool exists, struct ocre_error *error)
{
	/* From a container with the same ID that could not finish */

	if (ocre_util_rm_rf(hidden) && errno != ENOENT) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to remove '%s': %s", hidden, strerror(errno));
		return -1;
	}

	if (ocre_util_create_directory(hidden, error)) {
		return -1;
	}

	int ret = ocre_container_files_copy(files, source, hidden, error);

	if (!ret && exists) {
		return fill(path, hidden, error);
	}

	if (!ret && !ocre_platform_rename_new(hidden, path)) {
		return 1;
	}

	/* Somebody else was faster */

	if (!ret && errno != EEXIST) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create '%s': %s", path, strerror(errno));
		ret = -1;
	}

	(void)ocre_util_rm_rf(hidden);

	return ret;
}

int ocre_volume_create(const char *workdir, const char *name, const struct ocre_image_files *files, const char *path,
		       const char *id, struct ocre_error *error)
{
	struct stat st;
	int ret = -1;
	char *all = get_path(workdir, NULL, error);
	char *target = all ? get_path(workdir, name, error) : NULL;
	char *hidden = target ? ocre_util_path("%s/.%s", all, id) : NULL;

	if (!hidden) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	} else if (ocre_util_create_directory(all, error)) {
		ret = -1;
	} else if (!stat(target, &st)) {
		/* It has to be a directory */

		ret = ocre_util_create_directory(target, error) || fill(target, NULL, error) ? -1 : 0;

		if (!ret && files && is_empty(target)) {
			ret = create_with_files(target, hidden, files, path, true, error);
		}
	} else if (files) {
		ret = create_with_files(target, hidden, files, path, false, error);
	} else if (!mkdir(target, 0755)) {
		ret = 1;
	} else {
		ret = ocre_util_create_directory(target, error);
	}

	free(hidden);
	free(target);
	free(all);

	return ret;
}

void ocre_volume_clean(const char *workdir)
{
	const struct dirent *entry;
	char *path = get_path(workdir, NULL, NULL);
	DIR *d = path ? opendir(path) : NULL;

	while (d && (entry = readdir(d))) {
		if (entry->d_name[0] != '.' || !strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		int rc = -1;
		char *hidden = ocre_util_path("%s/%s", path, entry->d_name);

		if (hidden && !strncmp(entry->d_name, FILLING_PREFIX, strlen(FILLING_PREFIX))) {
			char *volume = get_path(workdir, entry->d_name + strlen(FILLING_PREFIX), NULL);

			/* If this fails, the volume still needs the files. The next one tries it again. */

			if (volume && is_directory(volume)) {
				rc = move_files(hidden, volume, NULL) || (rmdir(hidden) && errno != ENOENT) ? -1 : 0;
			} else if (volume) {
				rc = ocre_util_rm_rf(hidden);
			}

			free(volume);
		} else if (hidden) {
			rc = ocre_util_rm_rf(hidden);
		}

		if (rc) {
			LOG_WRN("Failed to remove '%s' in '%s'", entry->d_name, path);
		}

		free(hidden);
	}

	if (d) {
		closedir(d);
	}

	free(path);
}

int ocre_volume_remove(const char *workdir, const char *name, struct ocre_error *error)
{
	int ret = -1;

	if (!ocre_is_valid_name(name)) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Volume '%s' does not exist", name);
		return -1;
	}

	char *path = get_path(workdir, name, error);
	if (!path) {
		return -1;
	}

	if (!is_directory(path)) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Volume '%s' does not exist", name);
	} else if (ocre_util_rm_rf(path)) {
		LOG_ERR("Failed to remove volume '%s'", name);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to remove all the files of volume '%s'", name);
	} else {
		ret = 0;
	}

	free(path);

	return ret;
}
