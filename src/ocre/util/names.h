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
 * @brief Check the ID of a new container
 *
 * @param container_id The ID. Can be NULL, for a random one.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return 0 if it is valid
 */
int ocre_util_check_container_id(const char *container_id, struct ocre_error *error);

#endif /* NAMES_H */
