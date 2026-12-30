/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_STORE_H
#define OCRE_STORE_H

#include <stdbool.h>

#include <ocre/error.h>

#include "../../ocre/container_config.h"

/**
 * @file
 * @brief What is kept on the disk for each container
 *
 * It is in `<workdir>/containers/<id>`:
 *
 * - config: The settings of the container. It is locked by the supervisor of the container for as long as it exists, so
 *   this is also how to know if there is one. Without this file, it is not a container.
 * - status: Exit status of the last run, in the format of ocre_container_wait(), or -1 if it did not end properly.
 *   After a space, there is "stopped" if the user or the system has stopped or killed the container. Missing if it was
 *   never started.
 * - ctl: Control socket of the supervisor of the container
 * - log: Output of the container since the user last started it. The oldest part is in log.old. Check output.h.
 * - restart: Only if the container has a restart policy, and the user wants it to be running. It is empty.
 * - rootfs: Directory with the root filesystem of the container. Only with the "filesystem" capability.
 */

/** Name of the control socket, in the directory of the container */
#define STORE_CONTROL_FILE   "ctl"

/** Instead of the exit status, while the container runs. So also if its process crashed, or if the system restarted. */
#define STORE_STATUS_UNKNOWN (-1)

/** How the last run has ended */
struct store_status {
	int exit_status; /**< In the format of ocre_container_wait(), or STORE_STATUS_UNKNOWN */
	bool stopped;	 /**< With stop or kill, and not by itself */
};

/** An open container. Both are file descriptors. */
struct store_entry {
	int dir;    /**< The directory of the container */
	int config; /**< Owns the lock, together with its duplicates in other processes */
};

/**
 * @brief Build a path. The result should be freed.
 */
char *ocre_store_path(const char *dir, const char *name);

/**
 * @brief Open a container
 *
 * @return 0 on success, negative on error. Only if errno is ENOENT, there is no such container. With any other error,
 * such as a missing permission, it can exist, and its image and its volumes are in use.
 */
int ocre_store_open(const char *containers_dir, const char *id, struct store_entry *entry);

/**
 * @brief Close a container. This releases the lock, if no other process has a duplicate of it.
 *
 * It can be called again for the same entry.
 */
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
 * @brief Read the configuration
 *
 * @param[out] config Should be cleared with ocre_container_config_clear(), even on failure
 */
int ocre_store_read_config(const struct store_entry *entry, struct ocre_container_config *config);

/**
 * @brief Save how the container has ended
 */
int ocre_store_write_status(const struct store_entry *entry, const struct store_status *status);

/**
 * @brief Read how the container has ended
 *
 * @return 0 on success, negative if the container was never started
 */
int ocre_store_read_status(const struct store_entry *entry, struct store_status *status);

/**
 * @brief Forget that the container was started
 */
void ocre_store_clear_status(const struct store_entry *entry);

/**
 * @brief Remember if the user wants the container to be running, with its restart policy
 *
 * This is still known if the power is lost just after it returns.
 */
void ocre_store_set_restart(const struct store_entry *entry, bool restart);

/**
 * @brief Check what was remembered by ocre_store_set_restart()
 */
bool ocre_store_get_restart(const struct store_entry *entry);

/**
 * @brief Remove a container and all its files. The caller must have the exclusive lock.
 *
 * @param[out] error Why it failed, or NULL
 *
 * @return As ocre_container_directory_remove()
 */
int ocre_store_remove(const char *containers_dir, const char *id, struct ocre_error *error);

#endif /* OCRE_STORE_H */
