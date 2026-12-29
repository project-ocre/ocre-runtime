/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "image_download.h"
#include "oci/load.h"

struct output {
	struct ocre_oci_load **load;
	struct ocre_error *error;
};

static int write_data(void *arg, const void *data, size_t size)
{
	const struct output *output = arg;

	if (!data) {
		/* After this, a signal can end the process */

		ocre_oci_load_destroy(*output->load);
		*output->load = NULL;
		return 0;
	}

	return ocre_oci_load_write(*output->load, data, size, output->error);
}

int ocre_image_download(struct ocre_oci_load **load, const char *url, int messages_fd, struct ocre_error *error)
{
	struct output output = {.load = load, .error = error};

	return ocre_platform_download(url, write_data, &output, messages_fd, error) ? -1 : 0;
}
