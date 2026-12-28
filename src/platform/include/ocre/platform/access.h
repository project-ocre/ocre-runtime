/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_ACCESS_H
#define OCRE_PLATFORM_ACCESS_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Check if this process is allowed to read a directory, and to use the files in it
 *
 * This is only about permissions. If there is another problem, such as a directory that does not exist, this is true.
 *
 * @param path The directory
 * @param[out] user If this is not allowed, the name of the user that runs this process
 * @param size The size of the buffer for the name
 */
bool ocre_platform_may_read_directory(const char *path, char *user, size_t size);

/**
 * @brief Check if an open file belongs to the user of this process or to root, and if nobody else can use it
 *
 * If the system has no users, this is true.
 */
bool ocre_platform_is_private(int fd);

#endif /* OCRE_PLATFORM_ACCESS_H */
