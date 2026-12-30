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

#include "document.h"

struct ocre_error;

/**
 * @file
 * @brief Stores the images of a file: a tar file with the image layout of OCI
 *
 * The file arrives in pieces of any size, and is never in memory. Its parts are first stored under a hidden name,
 * because index.json can be the last one. If it is the first one, the parts that no image needs are left out, and a
 * file that is too large for the free space is refused before its layers. Everything is checked before an image exists.
 *
 * The parts can also come from a registry, one after the other, when they are needed.
 *
 * If the trusted keys are required, an image without a valid signature is refused before its layers are stored.
 */

/** What to do with the file */
struct ocre_oci_load_options {
	const char *images_dir;	      /**< The directory of the images. It must exist. */
	const char *config_dir;	      /**< The directory with the trusted keys. It does not have to exist. */
	const char *name;	      /**< The name for the image, instead of the one in the file. NULL for that one */
	bool nameless;		      /**< The image gets no name, because somebody asked for its digest */
	const char *const *platforms; /**< The ones that Ocre runs, the best first, ending with NULL */
	const char *const *formats;   /**< The ones of compiled programs that Ocre runs. NULL to accept all of them. */
	uint64_t max_size;	      /**< How large the tar file of a layer can be */
	bool keep_compressed;	      /**< Also keep the layers as they came. ocre save needs them. */

	/** An image is stored now, with this name, or NULL if it has none. The digest has "sha256:". Can be NULL. */
	void (*loaded)(void *context, const char *name, const char *digest);

	/**
	 * Something that is not an error: the program of an image does not fit in the memory now. This is only checked
	 * if the function is not NULL. It comes before loaded.
	 */
	void (*warning)(void *context, const char *text);

	void *context; /**< For loaded and warning */

	/**
	 * Write a part that is needed to a file. The caller checks its content. Returns 0 on success, negative on
	 * failure. NULL if everything comes with ocre_oci_load_write().
	 */
	int (*fetch)(void *context, const struct ocre_oci_descriptor *part, int fd, struct ocre_error *error);

	/**
	 * Get the index with the signatures of an image, and maybe more. *text is NULL if there is none. Otherwise, it
	 * is freed with free(). If they are needed, it is worth to ask more than one server. *next is the first one,
	 * from 0, and then the one to ask if none of these is valid, or 0 if there is no other. Returns 0 on success,
	 * negative on failure. NULL if there is no fetch.
	 */
	int (*find_signatures)(void *context, const uint8_t digest[OCRE_OCI_DIGEST_SIZE], bool needed, size_t *next,
			       char **text, size_t *size, struct ocre_error *error);

	void *fetch_context; /**< For fetch and find_signatures */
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
 * @brief Fetch what one image needs, instead of reading a file
 *
 * First the documents, then the checks, and the layers only if Ocre can run the image and has the space for it. What is
 * already here is not fetched.
 *
 * @param load The options need fetch, and a name or nameless
 * @param image Its manifest, or an index with several platforms
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success. Then ocre_oci_load_finish() stores it. Negative on failure
 */
int ocre_oci_load_fetch(struct ocre_oci_load *load, const struct ocre_oci_descriptor *image, struct ocre_error *error);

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
