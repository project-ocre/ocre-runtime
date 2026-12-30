/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_FREE_SPACE_H
#define OCRE_PLATFORM_FREE_SPACE_H

#include <stdint.h>

/**
 * @brief Ask how much can still be written to a file system
 *
 * @param path A file or directory in it
 * @param[out] size In bytes. File systems need some of it for themselves.
 *
 * @return 0 on success, negative if the file system does not say it
 */
int ocre_platform_get_free_space(const char *path, uint64_t *size);

#endif /* OCRE_PLATFORM_FREE_SPACE_H */
