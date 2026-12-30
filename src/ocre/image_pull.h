/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_PULL_H
#define IMAGE_PULL_H

struct ocre_error;
struct ocre_image_options;
struct ocre_oci_load;

/**
 * @file
 * @brief Downloads an image from a registry. The caller has the lock of the images only for the last step.
 */

/** An image on its way from a registry */
struct ocre_image_pull;

/**
 * @brief Check if there is something to download for ocre_image_options::if_registry
 *
 * @return 1 if yes, 0 if the name only belongs to an image of this device, negative on failure
 */
int ocre_image_pull_is_possible(const char *workdir, const char *name, struct ocre_error *error);

/**
 * @brief Download an image
 *
 * After this, only ocre_oci_load_finish() with ocre_image_pull_get_load() is missing.
 *
 * @param workdir The working directory
 * @param name The name of the image. Without a registry, it is completed with the default one of the user.
 * @param messages_fd For the progress, if it is a terminal. Only on Linux
 * @param options Can be NULL
 * @param error Why it failed. Can be NULL.
 *
 * @return To be ended with ocre_image_pull_end(), or NULL on failure
 */
struct ocre_image_pull *ocre_image_pull_start(const char *workdir, const char *name, int messages_fd,
					      const struct ocre_image_options *options, struct ocre_error *error);

/** @brief Get the image */
struct ocre_oci_load *ocre_image_pull_get_load(const struct ocre_image_pull *pull);

/** @brief Free the memory, and remove what was not stored. NULL does nothing. */
void ocre_image_pull_end(struct ocre_image_pull *pull);

/**
 * @brief Check the user and the password for a registry
 *
 * This can take a while. After it, only ocre_registry_login_save() is missing, for which the caller needs a lock.
 *
 * @param login From ocre_registry_login_encode(), or NULL to only check the name of the registry
 *
 * @return 0 on success, negative on failure
 */
int ocre_image_check_login(const char *workdir, const char *registry, const char *login, struct ocre_error *error);

#endif /* IMAGE_PULL_H */
