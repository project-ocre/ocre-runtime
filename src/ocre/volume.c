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
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "util/directory.h"
#include "util/rm_rf.h"
#include "util/string_array.h"
#include "volume.h"

LOG_MODULE_REGISTER(volume, CONFIG_OCRE_LOG_LEVEL);

/* Create the volume if needed, and get the mount for its directory */
static char *resolve(const char *volumes_dir, const char *mount)
{
	if (!volumes_dir) {
		LOG_ERR("Volumes are not supported");
		return NULL;
	}

	/* The first one is the end of the source of the mount */

	if (strchr(volumes_dir, ':')) {
		LOG_ERR("Volumes need a working directory without ':' in its path");
		return NULL;
	}

	size_t size = strlen(volumes_dir) + strlen("/") + strlen(mount) + 1;

	char *resolved = malloc(size);
	if (!resolved) {
		LOG_ERR("Failed to allocate memory for mount");
		return NULL;
	}

	/* Stop at the end of the source while creating the directory */

	size_t source_len = strcspn(mount, ":");

	snprintf(resolved, size, "%s/%.*s", volumes_dir, (int)source_len, mount);

	if (ocre_util_create_directory(volumes_dir) || ocre_util_create_directory(resolved)) {
		free(resolved);
		return NULL;
	}

	strcat(resolved, mount + source_len);

	return resolved;
}

char **ocre_volume_resolve_mounts(const char *volumes_dir, const char **mounts)
{
	char **resolved = ocre_util_string_array_deep_dup(mounts);
	if (!resolved) {
		LOG_ERR("Failed to allocate memory for mounts");
		return NULL;
	}

	for (size_t i = 0; resolved[i]; i++) {
		if (resolved[i][0] == '/') {
			continue;
		}

		char *mount = resolve(volumes_dir, resolved[i]);
		if (!mount) {
			ocre_util_string_array_free(resolved);
			return NULL;
		}

		free(resolved[i]);
		resolved[i] = mount;
	}

	return resolved;
}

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
static char *get_path(const char *workdir, const char *name)
{
	size_t size = strlen(workdir) + strlen("/" OCRE_VOLUMES_DIR "/") + (name ? strlen(name) : 0) + 1;

	char *path = malloc(size);
	if (!path) {
		LOG_ERR("Failed to allocate memory for volume path");
		return NULL;
	}

	snprintf(path, size, "%s/" OCRE_VOLUMES_DIR "%s%s", workdir, name ? "/" : "", name ? name : "");

	return path;
}

static bool is_directory(const char *path)
{
	struct stat st;

	return !stat(path, &st) && S_ISDIR(st.st_mode);
}

int ocre_volume_list(const char *workdir, void (*callback)(void *arg, const char *name), void *arg)
{
	int ret = 0;
	const struct dirent *entry;

	char *path = get_path(workdir, NULL);
	if (!path) {
		return -1;
	}

	/* It is only created with the first volume */

	DIR *d = opendir(path);
	if (!d && errno != ENOENT) {
		LOG_ERR("Failed to open directory '%s': errno=%d", path, errno);
		ret = -1;
	}

	free(path);

	while (d && !ret && (entry = readdir(d))) {
		if (!ocre_is_valid_name(entry->d_name)) {
			continue;
		}

		path = get_path(workdir, entry->d_name);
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

int ocre_volume_remove(const char *workdir, const char *name)
{
	int ret = -1;

	if (!ocre_is_valid_name(name)) {
		LOG_ERR("Invalid volume name");
		return -1;
	}

	char *path = get_path(workdir, name);
	if (!path) {
		return -1;
	}

	if (!is_directory(path)) {
		LOG_ERR("Volume '%s' does not exist", name);
	} else if (ocre_util_rm_rf(path)) {
		LOG_ERR("Failed to remove volume '%s'", name);
	} else {
		ret = 0;
	}

	free(path);

	return ret;
}
