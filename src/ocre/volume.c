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

#include <ocre/common.h>
#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/rename.h>

#include "util/directory.h"
#include "util/rm_rf.h"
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

	while (d && !ret && (entry = readdir(d))) {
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

	if (d) {
		closedir(d);
	}

	return ret;
}

/* Copy the files into a directory that nobody can use, because the name of a volume cannot begin with a '.' */
static int create_with_files(const char *path, const char *hidden, const struct ocre_image_files *files,
			     const char *source, struct ocre_error *error)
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

		ret = ocre_util_create_directory(target, error);
	} else if (files) {
		ret = create_with_files(target, hidden, files, path, error);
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

		char *hidden = ocre_util_path("%s/%s", path, entry->d_name);

		if (!hidden || ocre_util_rm_rf(hidden)) {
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
