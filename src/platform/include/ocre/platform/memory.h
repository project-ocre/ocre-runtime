/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_MEMORY_H
#define OCRE_PLATFORM_MEMORY_H

#include <stddef.h>

/**
 * @file
 * @brief The memory of the images and of the containers
 *
 * A platform can take it from another place than malloc(), such as an external RAM.
 */

/**
 * @brief Allocate memory, aligned for any type
 *
 * @return The memory, or NULL if there is not enough
 */
void *ocre_platform_malloc(size_t size);

/**
 * @brief Release memory of ocre_platform_malloc() or ocre_platform_realloc()
 *
 * @param p The memory. NULL does nothing.
 */
void ocre_platform_free(void *p);

/**
 * @brief Change the size of memory of ocre_platform_malloc(), as realloc() does
 *
 * @return The memory, which can be at another address, or NULL if there is not enough. Then the old one is still valid.
 */
void *ocre_platform_realloc(void *p, size_t size);

#endif /* OCRE_PLATFORM_MEMORY_H */
