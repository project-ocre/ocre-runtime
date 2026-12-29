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

/**
 * @brief Remove what belongs to no image: directories that are not complete, and layers
 *
 * If an image cannot be read, all the layers stay, because it is not known which ones it needs.
 *
 * @param images_dir The directory of the images
 * @param hidden Also remove the hidden files, which somebody could be writing now. This is for the start.
 *
 * @return 0 on success, -1 on error. Then something could still be there.
 */
int ocre_oci_store_clean(const char *images_dir, bool hidden);

#endif /* OCRE_OCI_STORE_H */
