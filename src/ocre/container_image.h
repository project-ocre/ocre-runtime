/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_IMAGE_H
#define CONTAINER_IMAGE_H

#include "oci/info.h"

/**
 * @file
 * @brief The image of a container
 */

struct ocre_container_config;
struct ocre_image_files;
struct ocre_error;

/** What a container gets from its image, and from its own settings */
struct ocre_container_image {
	struct ocre_oci_info info;
	char *path;	  /**< The file with the program, which can be a part of it */
	char **arguments; /**< With the name of the program as the first one */
	char **environment;
	struct ocre_image_files *files; /**< NULL if the image has only a program */
};

/**
 * @brief Find the image for a new container
 *
 * The container always uses this one, also if the name moves to another image. Nobody can remove the image until the
 * container is saved: the caller has to make sure of that.
 *
 * @param context_workdir The working directory of the context
 * @param text What the user has written: a name, or the start of a digest
 * @param error Why it failed: OCRE_ERROR_NOT_FOUND if there is no such image. Can be NULL.
 *
 * @return Its digest as text, for the settings of the container. To be freed by the caller. NULL on failure.
 */
char *ocre_container_image_find(const char *context_workdir, const char *text, struct ocre_error *error);

/**
 * @brief Check the image in the settings of a container, which were read from a file
 *
 * @return 0 if there is a name that can be shown to a user, and a digest. 1 if there is only the name, as from a
 * version before 0.9.0. -1 if there is not even that.
 */
int ocre_container_image_check(const struct ocre_container_config *config);

/**
 * @brief Read the image of a container
 *
 * @param context_workdir The working directory of the context
 * @param config The settings, with the digest
 * @param[out] image Should be cleared with ocre_container_image_clear(), even on failure
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_container_image_open(const char *context_workdir, const struct ocre_container_config *config,
			      struct ocre_container_image *image, struct ocre_error *error);

/** @brief Free the memory, and set everything to zero */
void ocre_container_image_clear(struct ocre_container_image *image);

#endif /* CONTAINER_IMAGE_H */
