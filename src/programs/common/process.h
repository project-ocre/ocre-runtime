/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PROCESS_H
#define OCRE_PROCESS_H

#include <sys/types.h>

#include "store.h"

/*
 * The process of a container
 *
 * It runs the same server as the daemon, but with a single container, and ends when the container exits. All that it
 * needs is in the directory of the container, so it does not matter who starts it.
 */

/**
 * @brief Fork a process that does not depend on who starts it
 *
 * It has its own session, and only the standard streams and these file descriptors.
 *
 * @param keep File descriptors to keep. Can be NULL if there are none.
 */
pid_t ocre_process_fork(const int *keep, int count);

/**
 * @brief Start the process of a container
 *
 * @param workdir Absolute path of the working directory
 * @param id The ID of the container
 * @param entry The container, with the exclusive lock. The process keeps the lock until it ends.
 * @param client Socket that is already connected to who starts the process. The process writes one byte to it when it
 * is ready for the requests, or closes it if the container cannot be loaded.
 *
 * @return The PID of the process, or negative on failure
 */
pid_t ocre_process_start(const char *workdir, const char *id, const struct store_entry *entry, int client);

/**
 * @brief Check if a container can be loaded, in another process, because an invalid image could crash it
 *
 * This also creates its root filesystem.
 *
 * @return 0 if it can
 */
int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *config);

#endif /* OCRE_PROCESS_H */
