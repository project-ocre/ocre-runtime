/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_RENAME_H
#define OCRE_PLATFORM_RENAME_H

/**
 * @brief Give another name to a file or directory, but only if nothing has this name yet
 *
 * rename() replaces a file, and also an empty directory that somebody else could already be using.
 *
 * @return 0 on success, -1 on error, with errno. It is EEXIST if there is already something.
 */
int ocre_platform_rename_new(const char *path, const char *new_path);

#endif /* OCRE_PLATFORM_RENAME_H */
