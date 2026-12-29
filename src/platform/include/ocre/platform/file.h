/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_FILE_H
#define OCRE_PLATFORM_FILE_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Load a program into the memory
 *
 * It can be a part of a larger file. The memory can be changed, and this does not change the file. Only a regular file
 * can be loaded.
 *
 * @param path Path of the file
 * @param offset Where the program begins in the file
 * @param[in,out] size How many bytes to load. With 0, everything after the offset, and then its size is stored here.
 * @return The content, or NULL on error, with errno. It is EINVAL if there is nothing to load, or if the file is
 * smaller than that.
 */
void *ocre_platform_load_file(const char *path, uint64_t offset, size_t *size);

/**
 * @brief Release what ocre_platform_load_file() returned
 *
 * @param buffer The content of the file. NULL does nothing.
 * @param size The size that ocre_platform_load_file() stored
 * @return 0 on success, -1 on error
 */
int ocre_platform_unload_file(void *buffer, size_t size);

#endif /* OCRE_PLATFORM_FILE_H */
