/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_STORE_H
#define OCRE_STORE_H

#include <stdbool.h>
#include <time.h>

#include "../../ocre/container_config.h"

/*
 * What is kept on the disk for each container, in <workdir>/containers/<id>:
 *
 *   config    The settings of the container. It is locked by the process of the container for as long as it exists, so
 *             this is also how to know if there is one. Without this file, it is not a container.
 *   status    Exit status of the last run, in the format of ocre_container_wait(), or -1 if it did not end properly.
 *             Missing if it was never started.
 *   ctl       Control socket of the process of the container
 *   log       Output of a detached container, since it was last started
 *   restart   Name of the supervisor that starts the container again when it exits. Only if the container has a restart
 *             policy, and the user wants it to be running. Empty if there is no supervisor, because the daemon was
 *             stopped.
 *   rootfs/   Root filesystem of the container. Only with the "filesystem" capability.
 */

#define STORE_CONTROL_FILE   "ctl"
#define STORE_LOG_FILE	     "log"

/** Instead of the exit status, while the container runs. So also if its process crashed, or if the system restarted. */
#define STORE_STATUS_UNKNOWN (-1)

/** An open container. Both are file descriptors. */
struct store_entry {
	int dir;
	int config; /**< Owns the lock, together with its duplicates in other processes */
};

/**
 * @brief Build a path. The result should be freed.
 */
char *ocre_store_path(const char *dir, const char *name);

/**
 * @brief Open a container
 *
 * @return 0 on success, negative if there is no such container
 */
int ocre_store_open(const char *containers_dir, const char *id, struct store_entry *entry);

void ocre_store_close(struct store_entry *entry);

/**
 * @brief Try to lock the container, so no process can be started for it. Released by ocre_store_close().
 *
 * @param exclusive False if others can also read it at the same time
 *
 * @return 0 on success, negative if it is locked by somebody else or was removed
 */
int ocre_store_lock(const struct store_entry *entry, bool exclusive);

/**
 * @brief Save the configuration. From now on, the directory is a container.
 */
int ocre_store_write_config(const char *dir, const struct ocre_container_config *config);

/**
 * @brief Read the configuration
 *
 * @param[out] config Should be cleared with ocre_container_config_clear(), even on failure
 */
int ocre_store_read_config(const struct store_entry *entry, struct ocre_container_config *config);

/**
 * @brief Save the exit status
 */
int ocre_store_write_status(const struct store_entry *entry, int exit_status);

/**
 * @brief Read the exit status
 *
 * @return 0 on success, negative if the container was never started
 */
int ocre_store_read_status(const struct store_entry *entry, int *exit_status);

/**
 * @brief Forget that the container was started
 */
void ocre_store_clear_status(const struct store_entry *entry);

/**
 * @brief Wait until there is no process for the container. The lock is then shared, and released by ocre_store_close().
 *
 * @return 0 on success, negative if the container was removed
 */
int ocre_store_wait(const struct store_entry *entry);

/**
 * @brief Set the supervisor that is in charge of the container
 *
 * @param name The name of the supervisor. Can be empty.
 */
int ocre_store_set_supervisor(const struct store_entry *entry, const char *name);

/**
 * @brief Check if this supervisor is in charge of the container
 */
bool ocre_store_is_supervisor(const struct store_entry *entry, const char *name);

/**
 * @brief The container should not start again
 *
 * @return 0 on success, negative if nobody was going to start it
 */
int ocre_store_clear_supervisor(const struct store_entry *entry);

/**
 * @brief Remove a container and all its files. The caller must have the exclusive lock.
 */
int ocre_store_remove(const char *containers_dir, const char *id);

/**
 * @brief Get the containers, from the oldest to the newest
 *
 * @param[out] ids NULL-terminated array. Should be freed with ocre_util_string_array_free().
 *
 * @return The number of containers, or negative on failure
 */
int ocre_store_list(const char *containers_dir, char ***ids);

#endif /* OCRE_STORE_H */
