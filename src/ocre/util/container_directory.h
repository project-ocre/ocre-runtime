/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_DIRECTORY_H
#define CONTAINER_DIRECTORY_H

/**
 * Remove the directory of a container, with all its files.
 *
 * It is first renamed, so that the name is available immediately, and nobody finds a container without some of its
 * files.
 *
 * @param path The path to the directory of the container
 * @return 0 if there is nothing with this name anymore, -1 on error
 */
int ocre_util_remove_container_directory(const char *path);

#endif /* CONTAINER_DIRECTORY_H */
