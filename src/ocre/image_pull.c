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

#include <ocre/common.h>
#include <ocre/platform/config.h>
#include <ocre/platform/download.h>
#include <ocre/platform/log.h>

#include "image_pull.h"

LOG_MODULE_REGISTER(image_pull, CONFIG_OCRE_LOG_LEVEL);

int ocre_image_pull(const char *workdir, const char *url, const char *name, int messages_fd)
{
	struct stat st;

	if (!ocre_is_valid_name(name)) {
		LOG_ERR("Invalid image name");
		return -1;
	}

	size_t size = strlen(workdir) + strlen("/images/") + strlen(name) + 1;

	char *path = malloc(size);
	if (!path) {
		LOG_ERR("Failed to allocate memory for image path");
		return -1;
	}

	snprintf(path, size, "%s/images/%s", workdir, name);

	int ret = 1;

	if (stat(path, &st)) {
		ret = ocre_platform_download_file(url, path, messages_fd) ? -1 : 0;
	}

	free(path);

	return ret;
}
