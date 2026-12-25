/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/platform/config.h>

#include "tests.h"

static int check(int rc, const char *what)
{
	if (rc < 0) {
		printf("Failed to create %s: %s\n", what, strerror(errno));
	}

	return rc < 0;
}

static int write_images(void)
{
	char path[128];

	for (const struct ocre_test_image *image = ocre_test_images; image->name; image++) {
		snprintf(path, sizeof(path), CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY "/images/%s", image->name);

		int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (check(fd, path)) {
			return -1;
		}

		ssize_t written = write(fd, image->data, image->size);
		close(fd);

		if (written != (ssize_t)image->size) {
			printf("Failed to write %s\n", path);
			return -1;
		}
	}

	return 0;
}

/* The first program that NuttX starts. Everything is in a tmpfs, that the board mounts at /tmp. */
int main(void)
{
	if (check(mkdir(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY, 0755), "the working directory") ||
	    check(mkdir(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY "/images", 0755), "the images directory") ||
	    write_images()) {
		return 1;
	}

	return ocre_test_suite();
}
