/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef NAMES_H
#define NAMES_H

/* checks the names of a new container and its image
 * container_id can be null, for a random one
 * returns 0 if both are valid
 */
int ocre_util_check_names(const char *image, const char *container_id);

#endif /* NAMES_H */
