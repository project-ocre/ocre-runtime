/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_LOAD_H
#define OCRE_OCI_LOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct ocre_error;

/**
 * @file
 * @brief Stores the images of a file: a tar file with the image layout of OCI
 *
 * The file arrives in pieces of any size, and is never in memory. Its parts are first stored under a hidden name,
 * because index.json can be the last one. If it is the first one, the parts that no image needs are left out, and a
 * file that is too large for the free space is refused before its layers. Everything is checked before an image exists.
 */

/** What to do with the file */
struct ocre_oci_load_options {
	const char *images_dir;	      /**< The directory of the images. It must exist. */
	const char *name;	      /**< The name for the image, instead of the one in the file. NULL for that one */
	const char *const *platforms; /**< The ones that Ocre runs, the best first, ending with NULL */
	const char *const *formats;   /**< The ones of compiled programs that Ocre runs. NULL to accept all of them. */
	uint64_t max_size;	      /**< How large the tar file of a layer can be */
	bool keep_compressed;	      /**< Also keep the layers as they came. ocre save needs them. */
	void (*loaded)(void *context, const char *name); /**< An image is stored now. Can be NULL. */
	void *context;					 /**< For loaded */
};

/** A file that is being read */
struct ocre_oci_load;

/**
 * @brief Start to read a file
 *
 * @param options What to do. The texts are copied.
 * @param error Why it failed. Can be NULL.
 *
 * @return The file, to be freed with ocre_oci_load_destroy(), or NULL on failure
 */
struct ocre_oci_load *ocre_oci_load_create(const struct ocre_oci_load_options *options, struct ocre_error *error);

/** @brief Read the next piece. Returns 0 on success, negative on failure. Then it can only be destroyed. */
int ocre_oci_load_write(struct ocre_oci_load *load, const void *data, size_t size, struct ocre_error *error);

/**
 * @brief Check the images, and store them
 *
 * Only this function changes something that others can see. Nobody else can change the images while it runs: the caller
 * has to make sure of that. If one image fails, the ones before it are stored.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_load_finish(struct ocre_oci_load *load, struct ocre_error *error);

/** @brief Free the memory, and remove what is not needed. NULL does nothing. */
void ocre_oci_load_destroy(struct ocre_oci_load *load);

#endif /* OCRE_OCI_LOAD_H */
