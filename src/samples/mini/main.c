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
#include <sys/stat.h>
#include <errno.h>

#include <ocre/ocre.h>

#ifdef CONFIG_ARCH_POSIX
#include "nsi_main.h"
#endif

extern const unsigned char ocre_mini_sample_image[];
extern const size_t ocre_mini_sample_image_len;

static char *image_path(const char *workdir, const char *name)
{
	const size_t size = strlen(workdir) + strlen("/images/") + strlen(name) + 1;

	char *path = malloc(size);
	if (path) {
		snprintf(path, size, "%s/images/%s", workdir, name);
	}

	return path;
}

/* If the file already exists, it is not replaced. A file with the name of the image must always be complete, also if
 * the device loses its power now. So write it with another name first. The name of an image cannot begin with a dot.
 */
static int create_sample_file(const char *workdir)
{
	int rc = -1;
	struct stat st;
	char *path = image_path(workdir, "sample.wasm");
	char *temporary = image_path(workdir, ".sample");

	if (!path || !temporary) {
		fprintf(stderr, "Failed to allocate memory for sample path\n");
		goto finish;
	}

	if (!stat(path, &st)) {
		fprintf(stderr, "Sample file '%s' already exists\n", path);
		rc = 0;
		goto finish;
	}

	fprintf(stderr, "Creating sample file '%s'\n", path);

	int fd = open(temporary, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (fd == -1) {
		perror("Failed to create sample file");
		goto finish;
	}

	ssize_t bytes_written = write(fd, ocre_mini_sample_image, ocre_mini_sample_image_len);

	/* This writes what is still in the buffers, so it can fail too */

	if (close(fd) || bytes_written != (ssize_t)ocre_mini_sample_image_len || rename(temporary, path)) {
		perror("Failed to write to sample file");
		unlink(temporary);
		goto finish;
	}

	rc = 0;

finish:
	free(path);
	free(temporary);

	return rc;
}

static int run_sample(struct ocre_context *ocre)
{
	const char *workdir = ocre_context_get_working_directory(ocre);
	if (!workdir) {
		fprintf(stderr, "Failed to get working directory\n");
		return -1;
	}

	if (create_sample_file(workdir)) {
		fprintf(stderr, "Failed to create sample file\n");
		return -1;
	}

	struct ocre_error error;
	struct ocre_container *container =
		ocre_context_create_container(ocre, "sample.wasm", NULL, false, NULL, &error);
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
