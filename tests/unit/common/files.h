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

/** @brief Create a directory in the temporary directory */
void tmp_mkdir(const char *name);

/** @brief Check if there is something with this name in the temporary directory. Does not follow symbolic links. */
bool tmp_exists(const char *name);

/** @brief Number of open file descriptors of this process */
int count_open_fds(void);

#endif /* OCRE_TEST_FILES_H */
