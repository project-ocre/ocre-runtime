/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>

#include <ocre/platform/download.h>

int ocre_download_file(const char *url, const char *filepath)
{
	(void)url;
	(void)filepath;

	fprintf(stderr, "Downloading images is not supported on this platform\n");

	return -1;
}
