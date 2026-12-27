/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

#include "image_pull.h"

int ocre_context_pull_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
			    struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !url || !name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context, no URL or no name");
		return -1;
	}

	return ocre_image_pull(ocre_context_get_working_directory(context), url, name, messages_fd, error);
}
