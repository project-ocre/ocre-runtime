/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_PATH_H
#define OCRE_PLATFORM_PATH_H

/**
 * @brief Get the absolute path of a file or directory that exists
 *
 * @param path The path. If it is relative, it starts in the current directory, if the system has one.
 *
 * @return The absolute path, to be freed by the caller, or NULL on error
 */
char *ocre_platform_absolute_path(const char *path);

#endif /* OCRE_PLATFORM_PATH_H */
