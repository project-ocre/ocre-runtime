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
 * In the firmware of the boards, this only finds the ones of DATA in tests/unit/unit_tests.py.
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

/**
 * @brief Read a complete file of the temporary directory
 *
 * @param size Gets its size. Can be NULL.
 *
 * @return Its content, with a zero at the end. Free it with free().
 */
char *tmp_read_all(const char *name, size_t *size);

/** @brief Add data to the end of a file in the temporary directory */
void tmp_append(const char *name, const void *data, size_t size);

/** @brief Change the first byte of a file in the temporary directory. Its size stays. */
void tmp_change(const char *name);

/** @brief Remove a file of the temporary directory */
void tmp_unlink(const char *name);

/**
 * @brief Call a function with the name of each file that fits, such as tmp_for_each("layers/a*", tmp_unlink)
 *
 * @param pattern The name of the files in the temporary directory. There is one * in it, which takes the place of
 * anything except a slash, for example in "sha256-*-x".
 *
 * @return How many there were. At most 8.
 */
int tmp_for_each(const char *pattern, void (*call)(const char *name));

/** @brief Create a directory in the temporary directory */
void tmp_mkdir(const char *name);

/** @brief Check if there is something with this name in the temporary directory. Does not follow symbolic links. */
bool tmp_exists(const char *name);

/**
 * Two directories that are there before the test, for what only needs the path of one. They are different on Zephyr,
 * because it only has what is mounted.
 */
#ifdef __ZEPHYR__
#define HOST_DIRECTORY	     "/lfs"
#define OTHER_HOST_DIRECTORY OCRE_TEST_BOARD_DIRECTORY
#else
#define HOST_DIRECTORY	     "/tmp"
#define OTHER_HOST_DIRECTORY "/dev"
#endif

/**
 * @brief Create a symbolic link in the temporary directory
 *
 * @return false if the file system has no links, as on NuttX and Zephyr
 */
bool tmp_symlink(const char *target, const char *name);

/** @brief Number of open file descriptors of this process */
int count_open_fds(void);

/** @brief Copy a directory with everything in it. Both names are in the temporary directory. */
void tmp_copy(const char *from, const char *to);

#endif /* OCRE_TEST_FILES_H */
