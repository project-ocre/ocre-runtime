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

	return ocre_oci_load_write(*output->load, data, size, output->error);
}

int ocre_image_download(struct ocre_oci_load **load, const char *url, int messages_fd, struct ocre_error *error)
{
	struct output output = {.load = load, .error = error};
	const struct ocre_platform_request request = {
		.url = url,
		.write = write_data,
		.arg = &output,
		.messages = messages_fd,
	};
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(error);

	const int ret = downloads ? ocre_platform_download(downloads, &request, error) : -1;

	if (ret) {
		/* After the next line, a signal can end the process */

		ocre_oci_load_destroy(*load);
		*load = NULL;
	}

	ocre_platform_downloads_close(downloads);

	return ret ? -1 : 0;
}
