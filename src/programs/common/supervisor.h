/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SUPERVISOR_H
#define OCRE_SUPERVISOR_H

#include <stdbool.h>

#include "store.h"

/**
 * @file
 * @brief The supervisor of a container
 *
 * This is a process that exists for as long as the container runs. It starts the process of the container, which has
 * the runtime engine, and waits until it ends, for whatever reason. Then it saves the exit status and, if the container
 * has a restart policy, starts it again. It does not have the runtime engine, so it is small, and it cannot crash
 * together with the container.
 *
 * It listens on the control socket in the directory of the container, and serves the requests for it. All that it needs
 * is in this directory, so it does not matter who starts it.
 */

/** How long a container can take to end after the supervisor gets SIGTERM or SIGINT. Then it is killed. */
#define OCRE_SUPERVISOR_STOP_TIMEOUT_MS 10000

/**
 * @brief Start the supervisor of a container
 *
 * It ends if nobody requests to start the container. At boot, it starts the container by itself, in the same way as
 * when the restart policy starts it again.
 *
 * @param workdir Absolute path of the working directory
 * @param id The ID of the container
 * @param entry The container, with the exclusive lock. The supervisor keeps the lock until it ends.
 * @param client Socket that is already connected to who starts the supervisor. It writes one byte to it when it is
 * ready for the requests.
 * @param boot True to start the container, because the system or the daemon has started
 *
 * @return 0 on success, negative on failure
 */
int ocre_supervisor_start(const char *workdir, const char *id, const struct store_entry *entry, int client, bool boot);

#endif /* OCRE_SUPERVISOR_H */
