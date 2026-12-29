/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_NAMES_H
#define OCRE_OCI_NAMES_H

#include <stdint.h>

/**
 * @file
 * @brief The names of the images that are here: the file `names` in the directory of the images
 *
 * It has a line NAME=DIGEST for each name. A name is complete, so it has a tag. The format is described in
 * docs/how-it-works/StateInformation.md. These functions set errno. Nobody else can change the names at the same time:
 * the caller has to make sure of that.
 */

/**
 * @brief Get the digest that belongs to a name
 *
 * @param images_dir The directory of the images
 * @param name The name
 * @param[out] digest Its OCRE_OCI_DIGEST_SIZE bytes
 *
 * @return 0 on success, 1 if there is no such name, -1 on error
 */
int ocre_oci_names_find(const char *images_dir, const char *name, uint8_t *digest);

/**
 * @brief Give a name to an image, or take it away
 *
 * If the name belongs to another image, it leaves that one. If the power is lost, all the names are as before, or all
 * are as they should be.
 *
 * @param images_dir The directory of the images
 * @param name The name
 * @param digest The digest of the image, or NULL to remove the name
 *
 * @return 0 on success, 1 if the name to remove does not exist, -1 on error
 */
int ocre_oci_names_set(const char *images_dir, const char *name, const uint8_t *digest);

/**
 * @brief Go through all the names, in the order of the file
 *
 * @param images_dir The directory of the images
 * @param callback Gets each name with its digest. If it does not return 0, this is the end.
 * @param arg For the callback
 *
 * @return 0 on success, -1 on error, or what the callback returned
 */
int ocre_oci_names_list(const char *images_dir, int (*callback)(void *arg, const char *name, const uint8_t *digest),
			void *arg);

#endif /* OCRE_OCI_NAMES_H */
