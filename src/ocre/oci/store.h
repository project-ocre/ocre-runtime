/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_STORE_H
#define OCRE_OCI_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "info.h"

struct ocre_error;

/**
 * @file
 * @brief The images that are here
 *
 * The format is described in docs/how-it-works/StateInformation.md. These functions set errno. Nobody else can change
 * the images at the same time: the caller has to make sure of that.
 */

/** The directory of an image: "sha256-" and 64 hexadecimal digits, with the zero at the end */
#define OCRE_OCI_IMAGE_DIR_SIZE 72

/** @brief Get the name of the directory of an image from its digest */
void ocre_oci_store_get_dir(const uint8_t *digest, char *dir);

/**
 * @brief Read the settings of an image
 *
 * @param images_dir The directory of the images
 * @param dir The one of this image, in it
 * @param[out] info Should be cleared with ocre_oci_info_clear(), even on failure
 *
 * @return 0 on success, -1 on error. If this is not an image, errno is ENOENT.
 */
int ocre_oci_store_read_info(const char *images_dir, const char *dir, struct ocre_oci_info *info);

/** What ocre_oci_store_list() tells about an image */
struct ocre_oci_image {
	const char *name;		  /**< The complete name, or NULL if the image has lost it */
	const uint8_t *digest;		  /**< Its OCRE_OCI_DIGEST_SIZE bytes */
	const struct ocre_oci_info *info; /**< NULL if it cannot be read */
	int error;			  /**< Then this is the reason, as in errno. If it is damaged, it is EINVAL */
};

/**
 * @brief Go through the images: once for each name, and then the ones without a name
 *
 * @param images_dir The directory of the images
 * @param callback Gets each one. If it does not return 0, this is the end.
 * @param arg For the callback
 *
 * @return 0 on success, -1 on error, or what the callback returned. It is not an error if an image cannot be read: the
 * callback finds out.
 */
int ocre_oci_store_list(const char *images_dir, int (*callback)(void *arg, const struct ocre_oci_image *image),
			void *arg);

/**
 * @brief Find an image that has exactly this name
 *
 * The other names that ocre_oci_store_find() also tries do not count. Only the tag is added if there is none.
 *
 * @param images_dir The directory of the images
 * @param text What the user has written
 * @param[out] digest The digest of the image
 * @param[out] name Its complete name, to be freed by the caller. NULL if there is none. Can be NULL.
 * @param error Why it failed. Can be NULL.
 *
 * @return 1 if there is one, 0 if not or if the text is a digest, negative on error
 */
int ocre_oci_store_find_exact(const char *images_dir, const char *text, uint8_t *digest, char **name,
			      struct ocre_error *error);

/**
 * @brief Find an image by what the user has written
 *
 * This is a name, "sha256:" with at least 12 digits, or a name with a digest. A local name is also found with the names
 * that Docker and Podman use for it in their files.
 *
 * @param images_dir The directory of the images
 * @param text What the user has written
 * @param[out] digest The digest of the image
 * @param[out] name Its complete name, to be freed by the caller, or NULL if it was found by its digest. Can be NULL.
 * @param error Why it failed: OCRE_ERROR_NOT_FOUND if there is no such image. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_store_find(const char *images_dir, const char *text, uint8_t *digest, char **name,
			struct ocre_error *error);

/**
 * @brief Check if an image has another name than this one
 *
 * @param images_dir The directory of the images
 * @param digest The image
 * @param name The name that does not count, or NULL
 *
 * @return 1 if it has one, 0 if not, -1 on error
 */
int ocre_oci_store_has_name(const char *images_dir, const uint8_t *digest, const char *name);

/**
 * @brief Remove a name of an image. The last one also removes the image. Nobody can be using it.
 *
 * @param images_dir The directory of the images
 * @param digest The image
 * @param name The name, or NULL to remove the image with all its names
 *
 * @return 0 on success, -1 on error
 */
int ocre_oci_store_remove(const char *images_dir, const uint8_t *digest, const char *name);

/**
 * @brief Remove what belongs to no image: directories that are not complete, and layers
 *
 * If an image cannot be read, all the layers stay, because it is not known which ones it needs. It is not an error if
 * the image is damaged.
 *
 * @param images_dir The directory of the images
 * @param hidden Also remove the hidden files, which somebody could be writing now. This is for the start.
 *
 * @return 0 on success, -1 on error. Then something could still be there.
 */
int ocre_oci_store_clean(const char *images_dir, bool hidden);

#endif /* OCRE_OCI_STORE_H */
