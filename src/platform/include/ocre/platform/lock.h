/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_LOCK_H
#define OCRE_PLATFORM_LOCK_H

/**
 * @brief Lock a working directory for this process
 *
 * Only one process can use a working directory at a time. The lock is released by ocre_platform_unlock_directory(), or
 * when the process exits. On systems with a single process, such as Zephyr, this does nothing.
 *
 * @param path Path of the directory
 * @return A handle to pass to ocre_platform_unlock_directory() on success, -1 on error. errno is EBUSY if another
 * process holds the lock.
 */
int ocre_platform_lock_directory(const char *path);

/**
 * @brief Release the lock taken by ocre_platform_lock_directory()
 *
 * @param handle The handle returned by ocre_platform_lock_directory()
 */
void ocre_platform_unlock_directory(int handle);

#endif /* OCRE_PLATFORM_LOCK_H */
