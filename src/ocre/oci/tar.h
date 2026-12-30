/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_TAR_H
#define OCRE_OCI_TAR_H

#include <stddef.h>
#include <stdint.h>

#include "files.h"

struct ocre_error;

/**
 * @file
 * @brief Reads a tar file while it arrives, in pieces of any size
 *
 * It is used for the layers of an image, and for the file with the complete image. It only has names and one header in
 * memory, and never the content of a file.
 */

/** What to do with a tar file. All the functions get the context, and return 0 on success, negative on failure. */
struct ocre_oci_tar_options {
	uint64_t max_size; /**< The content of the files must end before this position */

	/** The next file. Its layer is not set. The texts are only there until this returns. */
	int (*entry)(void *context, const struct ocre_oci_file *file, struct ocre_error *error);

	/** A part of the content of the last file, without the padding. Can be NULL. */
	int (*content)(void *context, const void *data, size_t size, struct ocre_error *error);

	/** Write an error about a file that is not valid */
	void (*invalid)(void *context, const char *problem, struct ocre_error *error);

	/** Write the error for max_size. Always returns negative. */
	int (*too_large)(void *context, struct ocre_error *error);

	void *context;
};

/** A tar file that is being read */
struct ocre_oci_tar;

/** @brief Start to read a tar file. Returns NULL if there is no memory. Free it with ocre_oci_tar_destroy(). */
struct ocre_oci_tar *ocre_oci_tar_create(const struct ocre_oci_tar_options *options);

/** @brief Read the next piece. Returns 0 on success, negative on failure. Then it can only be destroyed. */
int ocre_oci_tar_write(struct ocre_oci_tar *tar, const void *data, size_t size, struct ocre_error *error);

/**
 * @brief Leave out the rest of the content of the last file
 *
 * To read only the names of a file on the disk.
 *
 * @return How many bytes the next piece has to be further on. 0 if nothing can be left out.
 */
uint64_t ocre_oci_tar_skip(struct ocre_oci_tar *tar);

/** @brief Check that the tar file is complete. Returns 0 on success, negative on failure. */
int ocre_oci_tar_finish(struct ocre_oci_tar *tar, struct ocre_error *error);

/** @brief Free the memory. NULL does nothing. */
void ocre_oci_tar_destroy(struct ocre_oci_tar *tar);

#endif /* OCRE_OCI_TAR_H */
