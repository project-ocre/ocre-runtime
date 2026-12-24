/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DIRECTORY_H
#define DIRECTORY_H

/**
 * Create a directory, if it does not exist. The parent directory must exist.
 *
 * @param path The path to the directory
 * @return 0 if the directory exists now, -1 on error
 */
int ocre_util_create_directory(const char *path);

#endif /* DIRECTORY_H */
