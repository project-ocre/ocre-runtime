/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef NAMES_H
#define NAMES_H

struct ocre_error;

/**
 * @brief Check the names of a new container and its image
 *
 * @param image The name of the image. NULL is not valid.
 * @param container_id The ID of the container. Can be NULL, for a random one.
 * @param error Why they are not valid. Can be NULL.
 *
 * @return 0 if both are valid
 */
int ocre_util_check_names(const char *image, const char *container_id, struct ocre_error *error);

#endif /* NAMES_H */
