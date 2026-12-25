/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "image_pull.h"

LOG_MODULE_REGISTER(pull, CONFIG_OCRE_LOG_LEVEL);

int ocre_context_pull_image(struct ocre_context *context, const char *url, const char *name, int messages_fd)
{
	if (!context || !url || !name) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	return ocre_image_pull(ocre_context_get_working_directory(context), url, name, messages_fd);
}
