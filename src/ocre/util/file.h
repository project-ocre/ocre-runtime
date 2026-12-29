/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FILE_H
#define FILE_H

#include <stddef.h>

/**
 * @file
 * @brief Small files that must survive a loss of the power. These functions set errno.
 */

/**
 * @brief Write a file, or replace it
 *
 * If this fails, or if the power is lost before it returns, the old content is still there, and never a part of the new
 * one. Until it is complete, the name of the new file begins with a '.'. Only the owner can read it.
 *
 * @param dir The directory of the file
 * @param name Its name
 * @param data The new content
 * @param len How many bytes it has
 *
 * @return 0 on success, -1 on error
 */
int ocre_util_replace_file(const char *dir, const char *name, const void *data, size_t len);

/**
 * @brief Read a complete file
 *
 * @param path The path to the file
 * @param[out] len How many bytes it has
 *
 * @return The content with a zero after it, to be freed by the caller, or NULL on error
 */
char *ocre_util_read_file(const char *path, size_t *len);

/** @brief Wait until the new and the removed names in a directory are on the disk, if the system can do it */
void ocre_util_sync_directory(const char *dir);

#endif /* FILE_H */
