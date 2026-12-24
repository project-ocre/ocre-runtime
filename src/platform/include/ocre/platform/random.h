/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_RANDOM_H
#define OCRE_PLATFORM_RANDOM_H

#include <stddef.h>

/**
 * @brief Get random numbers
 *
 * They are different each time that the program or the device starts, if there is a source of random numbers.
 *
 * @param buffer Where the random numbers will be stored
 * @param size How many bytes to store
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_random(void *buffer, size_t size);

#endif /* OCRE_PLATFORM_RANDOM_H */
