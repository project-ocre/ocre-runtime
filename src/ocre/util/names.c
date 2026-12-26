/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <ocre/common.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "names.h"

LOG_MODULE_REGISTER(names, CONFIG_OCRE_LOG_LEVEL);

int ocre_util_check_names(const char *image, const char *container_id)
{
	if (container_id && !ocre_is_valid_name(container_id)) {
		LOG_ERR("Invalid characters in container ID '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
			"cannot start with '.' or '-'",
			container_id);
		return -1;
	}

	if (!ocre_is_valid_name(image)) {
		LOG_ERR("Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
			"cannot start with '.' or '-'",
			image ? image : "");
		return -1;
	}

	return 0;
}
