/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_RANDOM_H
#define OCRE_PLATFORM_RANDOM_H

#include <stdbool.h>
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

/**
 * @brief Get random numbers for a container, without waiting until the system is ready
 *
 * Only for the driver "random" of the virtual files. A generator in the hardware can need a moment for each number, so
 * do not ask for many at once.
 *
 * @param buffer Where the random numbers will be stored. After a failure, its content is not defined
 * @param size How many bytes to store
 * @param secure Only accept numbers that nobody can predict, as for a key. If false, they are the same ones if the
 * system has them, and otherwise the best that there is
 *
 * @return 0 on success, or a negative errno value. Only if secure is true: -EAGAIN if the system is not ready yet, and
 * -ENOTSUP if it never will be, because it has no source of such numbers
 */
int ocre_platform_random_try(void *buffer, size_t size, bool secure);

#endif /* OCRE_PLATFORM_RANDOM_H */
