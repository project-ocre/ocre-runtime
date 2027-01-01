/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/error.h>

#include "files.h"
#include "tar.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

/* The size of a header. The content is left out, so there is never more to read at once. */
#define READ_SIZE 512

struct reader {
	struct ocre_oci_files *files;
	unsigned int layer;
};

static int add_entry(void *context, const struct ocre_oci_file *file, struct ocre_error *error)
{
	const struct reader *reader = context;
	struct ocre_oci_file copy = *file;

	copy.layer = reader->layer;

	return ocre_oci_files_add(reader->files, &copy, error);
}

static void report_invalid(void *context, const char *problem, struct ocre_error *error)
{
	(void)context;
	ocre_error_set(error, OCRE_ERROR_FAILED, "The image is damaged: %s", problem);
}

static int report_too_large(void *context, struct ocre_error *error)
{
	report_invalid(context, "a layer is too large", error);

	return -1;
}

static int read_headers(int fd, struct ocre_oci_tar *tar, struct ocre_error *error)
{
	char block[READ_SIZE];
	ssize_t count;
	struct stat st;
	uint64_t position = 0;
	int rc = fstat(fd, &st);

	/* Some systems can read a directory too, for example NuttX */

	if (!rc && S_ISDIR(st.st_mode)) {
		errno = EISDIR;
		rc = -1;
	}

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the files of the image: %s", strerror(errno));
		return -1;
	}

	while ((count = read(fd, block, sizeof(block))) > 0) {
		if (ocre_oci_tar_write(tar, block, (size_t)count, error)) {
			return -1;
		}

		const uint64_t size = (uint64_t)st.st_size;
		const uint64_t rest = ocre_oci_tar_skip(tar);

		position += (uint64_t)count;

		if (!rest) {
			continue;
		}

		/* It is possible to go behind the end, and then there would be nothing wrong until somebody reads it.
		 * An off_t can also be too small for the number, for example on NuttX.
		 */

		if (position > size || rest > size - position) {
			report_invalid(NULL, "a layer is not complete", error);
			return -1;
		}

		if (lseek(fd, (off_t)rest, SEEK_CUR) < 0) {
			count = -1;
			break;
		}

		position += rest;
	}

	if (count < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the files of the image: %s", strerror(errno));
		return -1;
	}

	return ocre_oci_tar_finish(tar, error);
}

int ocre_oci_files_read(struct ocre_oci_files *files, const char *path, unsigned int layer, struct ocre_error *error)
{
	struct reader reader = {.files = files, .layer = layer};
	const struct ocre_oci_tar_options options = {
		.max_size = INT64_MAX,
		.entry = add_entry,
		.invalid = report_invalid,
		.too_large = report_too_large,
		.context = &reader,
	};
	const int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the files of the image: %s", strerror(errno));
		return -1;
	}

	struct ocre_oci_tar *tar = ocre_oci_tar_create(&options);
	int ret = -1;

	if (tar) {
		ret = read_headers(fd, tar, error);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	ocre_oci_tar_destroy(tar);
	close(fd);

	return ret;
}
