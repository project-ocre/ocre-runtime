/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_WRITER_H
#define OCRE_PLATFORM_WRITER_H

#include <stddef.h>

/**
 * @brief Open a file descriptor that calls a function with everything that is written to it
 *
 * This is only available on the platforms with CONFIG_OCRE_CONTAINER_LOG_IN_RAM.
 *
 * @param func Function to call, from the thread that writes. It has to take all the data.
 * @param arg First argument of the function. It must be valid until the file descriptor is closed.
 *
 * @return The file descriptor, or -1 on failure. It should be closed with close().
 */
int ocre_platform_open_writer(void (*func)(void *arg, const void *data, size_t len), void *arg);

#endif /* OCRE_PLATFORM_WRITER_H */
