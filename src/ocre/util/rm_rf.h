/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef RM_RF_H
#define RM_RF_H

/**
 * Remove a file or directory recursively.
 *
 * It is not important how deep the tree is: directories are first moved to the top of it, with other names. So if
 * something cannot be removed, what is left can be in another place.
 *
 * @param path The path to the file or directory to remove
 * @return 0 on success, -1 on error (errno is set appropriately)
 *
 * Note: This function will attempt to remove as many files/directories as possible
 * even if some operations fail. The return value indicates if any errors occurred.
 */
int ocre_util_rm_rf(const char *path);

#endif /* RM_RF_H */
