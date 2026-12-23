/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "string_array.h"
#include "volumes.h"

LOG_MODULE_REGISTER(volumes, CONFIG_OCRE_LOG_LEVEL);

static int create_directory(const char *path)
{
	struct stat st;

	if (!mkdir(path, 0755)) {
		return 0;
	}

	int error = errno;

	if (stat(path, &st)) {
		LOG_ERR("Failed to create directory '%s': errno=%d", path, error);
		return -1;
	}

	if (!S_ISDIR(st.st_mode)) {
		LOG_ERR("'%s' is not a directory", path);
		return -1;
	}

	return 0;
}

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

	if (create_directory(volumes_dir) || create_directory(resolved)) {
		free(resolved);
		return NULL;
	}

	strcat(resolved, mount + source_len);

	return resolved;
}

char **volumes_resolve(const char *volumes_dir, const char **mounts)
{
	char **resolved = string_array_deep_dup(mounts);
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
			string_array_free(resolved);
			return NULL;
		}

		free(resolved[i]);
		resolved[i] = mount;
	}

	return resolved;
}
