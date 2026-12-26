/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_FILE_H
#define OCRE_PLATFORM_FILE_H

#include <stddef.h>

/**
 * @brief Load an image into the memory
 *
 * The memory can be changed, and this does not change the file. Only a regular file that is not empty can be loaded.
 *
 * @param path Path of the file
 * @param size Where to store the size of the file
 * @return The content of the file, or NULL on error, with errno
 */
void *ocre_platform_load_file(const char *path, size_t *size);

/**
 * @brief Release what ocre_platform_load_file() returned
 *
 * @param buffer The content of the file. NULL does nothing.
 * @param size The size that ocre_platform_load_file() stored
 * @return 0 on success, -1 on error
 */
int ocre_platform_unload_file(void *buffer, size_t size);

#endif /* OCRE_PLATFORM_FILE_H */
