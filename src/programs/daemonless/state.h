/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_DAEMONLESS_STATE_H
#define OCRE_DAEMONLESS_STATE_H

#include <stdbool.h>
#include <sys/types.h>

#include <ocre/ocre.h>
#include <ocre/ipc/protocol.h>

/*
 * State of the containers in the working directory
 *
 * Each container has a directory, <workdir>/containers/<id>, with:
 *
 *   config    What was requested when the container was created. It never changes. It is encoded as the message that
 *             creates a container in the IPC protocol.
 *   state     Status, PID of the process of the container and exit status. Only written by who holds the lock.
 *   lock      Locked by the process of the container while it runs, or for a moment by who starts or removes it.
 *             It has a copy of the state for who waits for the container, because it could be removed as soon as
 *             it exits.
 *   ctl       Control socket of a running container. It uses the IPC protocol, and is served by its process.
 *   log       Output of the container since it was last started. Check ocre/output.h.
 *   rootfs/   Root filesystem of the container. Only with the "filesystem" capability.
 *
 * The names starting with '.' are not containers. They are directories being created or removed.
 *
 * The lock is what tells if a container is running, because it is released even if its process
 * crashes.
 */

#define STATE_CONFIG_FILE  "config"
#define STATE_FILE	   "state"
#define STATE_LOCK_FILE	   "lock"
#define STATE_CONTROL_FILE "ctl"
#define STATE_ROOTFS_DIR   "rootfs"

struct container_state {
	ocre_container_status_t status;
	pid_t pid;	 /**< Process of the container. Zero if it is not running. */
	int exit_status; /**< In the format of ocre_container_wait() */
};

/**
 * @brief Build a path. The result should be freed.
 */
char *state_path(const char *dir, const char *name);

/**
 * @brief Write the configuration of a new container
 */
int state_write_config(const char *container_dir, const struct ocre_ipc_request *config);

/**
 * @brief Read the configuration of a container
 *
 * @param[out] config Should be cleared with ocre_ipc_request_clear(), even on failure
 */
int state_read_config(const char *container_dir, struct ocre_ipc_request *config);

/**
 * @brief Replace the state of a container
 *
 * @param lock The locked file descriptor of the lock file
 */
int state_write(const char *container_dir, int lock, const struct container_state *state);

/**
 * @brief Get the current state of a container
 *
 * If its process did not exit cleanly, the container is stopped, and its exit status is the one of a killed
 * container.
 */
int state_read(const char *container_dir, struct container_state *state);

/**
 * @brief Get the state of a container while holding the lock. Check state_read().
 */
int state_read_locked(const char *container_dir, struct container_state *state);

/**
 * @brief Lock a container that is not running
 *
 * The lock belongs to the file descriptor and its duplicates. It is released when all of them are closed.
 *
 * @return The file descriptor, or -1. errno is EBUSY if the container is in use.
 */
int state_lock(const char *container_dir);

/**
 * @brief Open the lock file, to wait for the container
 *
 * @return The file descriptor, or -1 if there is no such container
 */
int state_open_lock(const char *container_dir);

/**
 * @brief Wait until the container is not running, and get the state of the last run
 *
 * This works even if the container is removed in the meantime.
 *
 * @param lock File descriptor from state_open_lock(). It should be closed after this.
 */
int state_wait(int lock, struct container_state *state);

/**
 * @brief Remove all the files of a container. The caller must hold the lock.
 *
 * On success, the container does not exist anymore, even if it was not possible to remove some of the files.
 */
int state_remove(const char *container_dir);

#endif /* OCRE_DAEMONLESS_STATE_H */
