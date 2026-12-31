/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "image.h"
#include "image_download.h"
#include "oci/load.h"

struct output {
	struct ocre_oci_load *load;
	struct ocre_error *error;
};

static int write_data(void *arg, const void *data, size_t size)
{
	const struct output *output = arg;

	return ocre_oci_load_write(output->load, data, size, output->error);
}

struct ocre_oci_load *ocre_image_download(const char *workdir, const char *name,
					  const struct ocre_image_options *options, const char *url, int messages_fd,
					  struct ocre_error *error)
{
	/* From here until it is closed, a signal only cancels the download. So there are no unfinished files before. */

	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(error);

	if (!downloads) {
		return NULL;
	}

	struct output output = {.load = ocre_image_load(workdir, name, options, NULL, error), .error = error};
	const struct ocre_platform_request request = {
		.url = url,
		.write = write_data,
		.arg = &output,
		.messages = messages_fd,
	};

	if (output.load && ocre_platform_download(downloads, &request, error)) {
		ocre_oci_load_destroy(output.load);
		output.load = NULL;
	}

	ocre_platform_downloads_close(downloads);

	return output.load;
}
