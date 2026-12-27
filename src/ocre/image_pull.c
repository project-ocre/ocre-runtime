/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/download.h>
#include <ocre/platform/log.h>

#include "image_pull.h"
#include "ocre.h"
#include "util/directory.h"
#include "util/names.h"

LOG_MODULE_REGISTER(image_pull, CONFIG_OCRE_LOG_LEVEL);

int ocre_image_pull(const char *workdir, const char *url, const char *name, int messages_fd, struct ocre_error *error)
{
	struct stat st;

	if (ocre_util_check_names(name, NULL, error)) {
		return -1;
	}

	char *path = ocre_util_path("%s/" OCRE_IMAGES_DIR "/%s", workdir, name);
	if (!path) {
		LOG_ERR("Failed to allocate memory for image path");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	int ret = 1;

	if (stat(path, &st)) {
		ret = ocre_platform_download_file(url, path, messages_fd, error) ? -1 : 0;
	} else {
		ocre_error_set(error, OCRE_ERROR_EXISTS, "Image '%s' already exists", name);
	}

	free(path);

	return ret;
}
