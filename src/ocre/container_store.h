/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_STORE_H
#define CONTAINER_STORE_H

#include <stdbool.h>

#include "container_config.h"

/**
 * @file
 * @brief The containers that are kept in the working directory
 *
 * Each one has a directory in `<workdir>/containers` with its ID as the name, and with a file for its settings. Without
 * this file, it is not a container.
 *
 * The format is described in docs/how-it-works/StateInformation.md. These functions do not print anything. They set
 * errno.
 */

/**
 * @brief Save the settings of a container. From now on, the directory is a container.
 *
 * If this fails, or if the power is lost before it returns, there is never a part of the settings.
 *
 * @param dir The directory of the container
 *
 * @return 0 on success, -1 on error
 */
int ocre_container_store_write_config(const char *dir, const struct ocre_container_config *config);

/**
 * @brief Read the settings of a container
 *
 * @param dir The directory of the container
 * @param[out] config Should be cleared with ocre_container_config_clear(), even on failure
 *
 * @return 0 on success, -1 on error. If the settings are not valid, errno is EINVAL.
 */
int ocre_container_store_read_config(const char *dir, struct ocre_container_config *config);

/**
 * @brief Remember if the container has to start after a reset
 *
 * @param dir The directory of the container
 *
 * @return 0 on success, -1 on error
 */
int ocre_container_store_set_restart(const char *dir, bool restart);

/**
 * @brief Check what was remembered by ocre_container_store_set_restart()
 *
 * @return 1 if the container has to start, 0 if not, -1 on error
 */
int ocre_container_store_get_restart(const char *dir);

/**
 * @brief Get the IDs of the containers
 *
 * They are in the order in which they were created, or by name if the file system does not know when this was.
 *
 * @param containers_dir The directory with all the containers
 * @param[out] ids NULL-terminated array. Should be freed with ocre_util_string_array_free().
 *
 * @return The number of containers, or -1 on error
 */
int ocre_container_store_list(const char *containers_dir, char ***ids);

#endif /* CONTAINER_STORE_H */
