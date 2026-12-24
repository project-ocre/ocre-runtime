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

#include <ocre/common.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "image.h"

LOG_MODULE_REGISTER(image, CONFIG_OCRE_LOG_LEVEL);

int ocre_image_remove(const char *workdir, const char *name)
{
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

	int rc = remove(path);
	if (rc) {
		LOG_ERR("Failed to remove image '%s': errno=%d", name, errno);
	}

	free(path);

	return rc ? -1 : 0;
}
