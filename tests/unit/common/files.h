/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FILES_H
#define OCRE_TEST_FILES_H

#include <stdbool.h>
#include <stddef.h>

/** Path of the temporary directory of the current test */
extern char tmp_dir[];

/** @brief Create an empty temporary directory. Should be called by setUp(). */
void tmp_dir_create(void);

/** @brief Remove the temporary directory and everything in it. Should be called by tearDown(). */
void tmp_dir_remove(void);

/**
 * @brief Get the full path of something in the temporary directory
 *
 * @return A static buffer, which is only valid until a few more calls
 */
const char *tmp_path(const char *name);

/** @brief Create a file in the temporary directory */
void tmp_write(const char *name, const void *data, size_t size);

/**
 * @brief Read a file of the repository, such as "tests/unit/ocre/oci/data/needs.txt"
 *
 * In the firmware of the boards, this only finds the ones in tests/unit/boards.inc.
 *
 * @param size Gets its size. Can be NULL.
 *
 * @return Its content, with a zero at the end. Free it with free().
 */
char *read_repository_file(const char *path, size_t *size);

/**
 * @brief Read a file of the temporary directory
 *
 * @return How many bytes it has, but at most size
 */
size_t tmp_read(const char *name, void *data, size_t size);

/** @brief Create a directory in the temporary directory */
void tmp_mkdir(const char *name);

/** @brief Check if there is something with this name in the temporary directory. Does not follow symbolic links. */
bool tmp_exists(const char *name);

/**
 * @brief Create a symbolic link in the temporary directory
 *
 * @return false if the file system has no links, as on NuttX and Zephyr
 */
bool tmp_symlink(const char *target, const char *name);

/** @brief Number of open file descriptors of this process */
int count_open_fds(void);

#endif /* OCRE_TEST_FILES_H */
