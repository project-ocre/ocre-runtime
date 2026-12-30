/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_DIRECTORY_H
#define CONTAINER_DIRECTORY_H

/**
 * Give the directory of a container another name, so that nobody finds it anymore. This is fast.
 *
 * @param path The path to the directory of the container
 * @return The new path, to be freed, or NULL if it is still in the same place. If nobody removes it, Ocre does it when
 * it starts the next time.
 */
char *ocre_container_directory_move(const char *path);

/**
 * Remove the directory of a container, with all its files.
 *
 * It is first renamed, so that the name is available immediately, and nobody finds a container without some of its
 * files.
 *
 * @param path The path to the directory of the container
 * @return 0 on success, 1 if there is nothing with this name anymore, but some of the files are still there with
 * another name, and -1 if it is still in the same place
 */
int ocre_container_directory_remove(const char *path);

#endif /* CONTAINER_DIRECTORY_H */
