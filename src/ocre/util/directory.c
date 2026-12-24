/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <sys/stat.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "directory.h"

LOG_MODULE_REGISTER(directory, CONFIG_OCRE_LOG_LEVEL);

int ocre_util_create_directory(const char *path)
{
	int rc;
	struct stat st;

	rc = stat(path, &st);
	if (rc && errno == ENOENT) {
		LOG_INF("Directory '%s' does not exist, creating...", path);
		rc = mkdir(path, 0755);
		if (rc && errno == EEXIST) {
			/* Somebody else has just created it */

			rc = stat(path, &st);
		} else if (rc) {
			LOG_ERR("Failed to create directory '%s': errno=%d", path, errno);
			return -1;
		} else {
			return 0;
		}
	}

	if (rc) {
		LOG_ERR("Failed to check directory '%s': errno=%d", path, errno);
		return -1;
	}

	if (!S_ISDIR(st.st_mode)) {
		LOG_ERR("Path '%s' is not a directory", path);
		return -1;
	}

	LOG_INF("Directory '%s' already exists", path);

	return 0;
}
