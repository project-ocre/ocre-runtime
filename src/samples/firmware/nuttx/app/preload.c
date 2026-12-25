/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "preload.h"

static int create_directory(const char *path)
{
	if (mkdir(path, 0755) && errno != EEXIST) {
		printf("Failed to create '%s': %s\n", path, strerror(errno));
		return -1;
	}

	return 0;
}

static int write_file(const char *path, const struct ocre_firmware_image *image)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		return -1;
	}

	ssize_t written = write(fd, image->data, image->size);

	/* This writes what is still in the buffers, so it can fail too */

	return close(fd) || written != (ssize_t)image->size ? -1 : 0;
}

int ocre_firmware_preload(const char *working_directory)
{
	char path[PATH_MAX];
	char temporary[PATH_MAX];
	struct stat st;

	snprintf(path, sizeof(path), "%s/images", working_directory);

	if (create_directory(working_directory) || create_directory(path)) {
		return -1;
	}

	/* The device can lose its power at any time, so the final name only exists when the file is complete. The name
	 * of an image cannot begin with a dot.
	 */

	snprintf(temporary, sizeof(temporary), "%s/images/.preload", working_directory);

	for (const struct ocre_firmware_image *image = ocre_firmware_images; image->name; image++) {
		snprintf(path, sizeof(path), "%s/images/%s", working_directory, image->name);

		if (!stat(path, &st)) {
			continue;
		}

		if (write_file(temporary, image) || rename(temporary, path)) {
			printf("Failed to write '%s': %s\n", path, strerror(errno));
			unlink(temporary);
			return -1;
		}
	}

	return 0;
}
