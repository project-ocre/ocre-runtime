/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_LAYER_H
#define OCRE_OCI_LAYER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "document.h"
#include "files.h"

struct ocre_error;

/**
 * @file
 * @brief Reads a layer while it arrives, in pieces of any size
 *
 * It decompresses the layer, compares its size and both digests with the ones in the documents, and puts its files into
 * the table. It never has more than a small part of the layer in memory. Only gzip needs a lot: about 41 KB.
 */

/** What to do with a layer */
struct ocre_oci_layer_options {
	const struct ocre_oci_descriptor *descriptor; /**< From the manifest. Only used by ocre_oci_layer_create() */
	const uint8_t *diff_id;	      /**< From the config. The same. Not used for OCRE_OCI_MEDIA_WASM */
	uint64_t max_size;	      /**< How large the tar file can be. A small gzip file can become very large */
	unsigned int index;	      /**< Number of the layer. The first one is 0 */
	struct ocre_oci_files *files; /**< Where to add the files. Not used for OCRE_OCI_MEDIA_WASM */

	/**
	 * Store a part of the tar file, or of the program. This is called before the digest is known, so do not use the
	 * result before ocre_oci_layer_finish() has succeeded. Returns negative on failure, with errno. Can be NULL.
	 */
	int (*write)(void *context, const void *data, size_t size);
	void *context; /**< For write */
};

/** A layer that is being read */
struct ocre_oci_layer;

/**
 * @brief Start to read a layer
 *
 * @param options What to do. They are copied.
 * @param error Why it failed. Can be NULL.
 *
 * @return The layer, to be freed with ocre_oci_layer_destroy(), or NULL on failure
 */
struct ocre_oci_layer *ocre_oci_layer_create(const struct ocre_oci_layer_options *options, struct ocre_error *error);

/**
 * @brief Read the next piece
 *
 * @return 0 on success, negative on failure. Then the layer can only be destroyed.
 */
int ocre_oci_layer_write(struct ocre_oci_layer *layer, const void *data, size_t size, struct ocre_error *error);

/** @brief Check that the layer is complete, and compare the digests. Returns 0 on success, negative on failure */
int ocre_oci_layer_finish(struct ocre_oci_layer *layer, struct ocre_error *error);

/** @brief Free the memory. NULL does nothing. */
void ocre_oci_layer_destroy(struct ocre_oci_layer *layer);

/** How many bytes of the program ocre_oci_program_check() needs */
#define OCRE_OCI_PROGRAM_HEAD_SIZE 8

/**
 * @brief Check if a file is a program that Ocre can run
 *
 * @param path Its path, for the message
 * @param head The first OCRE_OCI_PROGRAM_HEAD_SIZE bytes of the file
 * @param size How many bytes head has. Less, if the file is smaller.
 * @param compiled true if the platform of the image is a processor, and false for "wasm"
 * @param error What it is instead. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_program_check(const char *path, const void *head, size_t size, bool compiled, struct ocre_error *error);

#endif /* OCRE_OCI_LAYER_H */
