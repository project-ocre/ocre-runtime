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

#include "util/directory.h"
#include "util/rm_rf.h"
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
