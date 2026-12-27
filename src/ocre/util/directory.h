/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DIRECTORY_H
#define DIRECTORY_H

struct ocre_error;

/**
 * Create a directory, if it does not exist. The parent directory must exist.
 *
 * @param path The path to the directory
 * @param error Why it failed. Can be NULL.
 * @return 0 if the directory exists now, -1 on error
 */
int ocre_util_create_directory(const char *path, struct ocre_error *error);

/**
 * Make a path from its parts, as printf() does. Nobody has to count the bytes.
 *
 * @param format The format of printf()
 * @return The path, to be freed by the caller, or NULL if there is no memory
 */
char *ocre_util_path(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif /* DIRECTORY_H */
