/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

#include "context.h"
#include "image.h"
#include "image_download.h"
#include "oci/load.h"

int ocre_context_download_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error)
{
	int ret = -1;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !url) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no URL");
		return -1;
	}

	struct ocre_oci_load *load = ocre_image_load(ocre_context_get_working_directory(context), name, options, error);

	if (load && !ocre_image_download(&load, url, messages_fd, error)) {
		ret = ocre_context_store_images(context, load, error);
	}

	ocre_oci_load_destroy(load);

	return ret;
}
