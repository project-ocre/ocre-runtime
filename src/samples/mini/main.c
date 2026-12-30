/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>

#include <ocre/ocre.h>

#ifdef CONFIG_ARCH_POSIX
#include "nsi_main.h"
#endif

extern const unsigned char ocre_mini_sample_image[];
extern const size_t ocre_mini_sample_image_len;

/* The image is in the memory of this program, and Ocre reads it from a file. So write one, and remove it afterwards. An
 * image that is already there with this name is replaced.
 */
static int load_sample_image(struct ocre_context *ocre)
{
	static const char name[] = "/sample.tar";
	int rc = -1;
	struct ocre_error error;

	const char *workdir = ocre_context_get_working_directory(ocre);
	if (!workdir) {
		fprintf(stderr, "Failed to get working directory\n");
		return -1;
	}

	const size_t size = strlen(workdir) + sizeof(name);
	char *path = malloc(size);
	if (!path) {
		fprintf(stderr, "Not enough memory\n");
		return -1;
	}

	snprintf(path, size, "%s%s", workdir, name);

	int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
	if (fd < 0) {
		perror("Failed to create the file of the image");
		free(path);
		return -1;
	}

	if (write(fd, ocre_mini_sample_image, ocre_mini_sample_image_len) != (ssize_t)ocre_mini_sample_image_len ||
	    lseek(fd, 0, SEEK_SET)) {
		perror("Failed to write the file of the image");
	} else if (ocre_context_load_image(ocre, fd, "sample", NULL, &error)) {
		fprintf(stderr, "Failed to load the image: %s\n", error.text);
		ocre_error_clear(&error);
	} else {
		rc = 0;
	}

	close(fd);
	unlink(path);
	free(path);

	return rc;
}

static int run_sample(struct ocre_context *ocre)
{
	if (load_sample_image(ocre)) {
		return -1;
	}

	struct ocre_error error;
	struct ocre_container *container = ocre_context_create_container(ocre, "sample", NULL, false, NULL, &error);
	if (!container) {
		fprintf(stderr, "Failed to create container: %s\n", error.text);
		ocre_error_clear(&error);
		return -1;
	}

	/* It is not detached, so this returns when the container has ended */

	int rc = ocre_container_start(container, &error);
	if (rc) {
		fprintf(stderr, "Failed to start container: %s\n", error.text);
		ocre_error_clear(&error);
	}

	if (ocre_context_remove_container(ocre, container, &error)) {
		fprintf(stderr, "Failed to remove container: %s\n", error.text);
		ocre_error_clear(&error);
		rc = -1;
	}

	return rc;
}

int main(int argc, char *argv[])
{
	int rc = -1;

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize the runtime engines\n");
	} else {
		struct ocre_error error;
		struct ocre_context *ocre = ocre_create_context(NULL, &error);
		if (!ocre) {
			fprintf(stderr, "Failed to create ocre context: %s\n", error.text);
			ocre_error_clear(&error);
		} else {
			rc = run_sample(ocre);
			ocre_destroy_context(ocre);
		}

		ocre_deinitialize();
	}

	/* Exit simulator on zephyr, also after a failure */

#ifdef CONFIG_ARCH_POSIX
	nsi_exit(rc ? 1 : 0);
#endif

	return rc ? 1 : 0;
}
