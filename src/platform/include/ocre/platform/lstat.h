/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/stat.h>

/**
 * @brief Get what is known about a file. If it is a symbolic link, this is about the link itself.
 *
 * Zephyr has no symbolic links, so there it is the same as stat().
 *
 * @return 0 on success, -1 on failure. In this case errno is set.
 */
int ocre_platform_lstat(const char *path, struct stat *buf);
