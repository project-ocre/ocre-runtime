/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_FREE_SPACE_H
#define OCRE_PLATFORM_FREE_SPACE_H

#include <stdint.h>

/**
 * @brief Ask how much can still be written to a file system
 *
 * @param path A file or directory in it
 * @param[out] size In bytes. File systems need some of it for themselves.
 *
 * @return 0 on success, negative if the file system does not say it
 */
int ocre_platform_get_free_space(const char *path, uint64_t *size);

/**
 * @brief Reserve the space for a file, so that nothing else can take it while the file is written
 *
 * The size of the file does not change. This does nothing if the system or the file system cannot do it. It must not
 * write zeros instead: a file system for flash, such as littlefs, never writes in the same place again, so the real
 * content would need the space a second time.
 *
 * @param fd An empty file, open for writing
 * @param size How much will be written
 *
 * @return 0 if the file can be written now, or -1 with errno if there is not enough space
 */
int ocre_platform_reserve_space(int fd, uint64_t size);

#endif /* OCRE_PLATFORM_FREE_SPACE_H */
