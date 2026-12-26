/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_LOCK_H
#define OCRE_PLATFORM_LOCK_H

#include <stdbool.h>

/**
 * @brief Lock a working directory for this process
 *
 * A context keeps its containers in memory, so no other process can use its working directory: the lock is exclusive.
 * The processes that keep the state of the containers in the working directory itself can use it at the same time, with
 * a shared lock.
 *
 * The lock is released by ocre_platform_unlock_directory(), or when the process exits. Zephyr has a single program
 * and no locks for files, so there it is a list in memory: a directory is still refused when it is locked under
 * another name, such as "/lfs/ocre/.".
 *
 * @param path Path of the directory
 * @param shared Allow other processes to lock the directory too, if their locks are also shared
 * @return A handle to pass to ocre_platform_unlock_directory() on success, -1 on error. errno is EBUSY if another
 * process holds a lock that is not compatible.
 */
int ocre_platform_lock_directory(const char *path, bool shared);

/**
 * @brief Release the lock taken by ocre_platform_lock_directory()
 *
 * @param handle The handle returned by ocre_platform_lock_directory()
 */
void ocre_platform_unlock_directory(int handle);

#endif /* OCRE_PLATFORM_LOCK_H */
