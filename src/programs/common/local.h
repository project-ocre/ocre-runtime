/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LOCAL_H
#define OCRE_LOCAL_H

#include <signal.h>
#include <stdbool.h>

#include <ocre/error.h>
#include <ocre/ipc/protocol.h>

/**
 * @file
 * @brief Serves the requests for the containers of a working directory
 *
 * If the container has a supervisor, it gets the request. If not, the container is not running, and all that there is
 * to know about it is in its directory.
 *
 * Any number of processes can use the same directory at the same time.
 */

/** A working directory that is open */
struct local;

/**
 * @brief Open a working directory, and create it if needed
 *
 * @param workdir The working directory. NULL for the default one.
 * @param shared True if others can also open it at the same time, if they allow the same. If not, this also removes
 * what is left of the containers that were not completely created or removed.
 * @param error Why it failed. Check ocre_error_set().
 *
 * @return The working directory, or NULL on failure
 */
struct local *ocre_local_open(const char *workdir, bool shared, struct ocre_error *error);

/**
 * @brief Close the working directory, and release its lock. The containers are not changed.
 */
void ocre_local_close(struct local *local);

/**
 * @brief Allow others to open the working directory. This can be used while they do.
 */
void ocre_local_unlock(struct local *local);

/**
 * @brief Serve a request
 *
 * @param fds The standard streams of the client, if the request needs them. Otherwise NULL.
 * @param client Socket of who sent the request. If it is disconnected while waiting for the container, give up. This
 * also kills a container that is not detached, if the request was to start it. Negative if there is no such socket.
 * @param wait_mask The signals to block while this waits for a container, or while a user is attached to it. If one of
 * the others arrives, this fails. NULL if no signal should do this.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear().
 */
void ocre_local_call(struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		     const sigset_t *wait_mask, struct ocre_ipc_message *answer);

/**
 * @brief Start the containers that should be running according to their restart policies
 *
 * This is for when the system or the daemon starts. The containers that are still running are not touched.
 *
 * @return 0 on success, negative if at least one failed. The others are started anyway.
 */
int ocre_local_boot(struct local *local);

/** How often to try again if ocre_local_shut_down() fails */
#define OCRE_SHUTDOWN_FAILURES 20

/**
 * @brief End the supervisors of all the containers, and the containers with them, because the system or the daemon is
 * stopping
 *
 * It is still known if the user wants the containers to be running, so ocre_local_boot() can start them again.
 *
 * @param force Do not let the supervisors save the exit status. Only if they do not end otherwise.
 *
 * @return How many supervisors there still were. Try again until there is none. Negative if they are not known, for
 * example because there are too many open files, or if we cannot end the last ones, because they are in another PID
 * namespace. Then give up after OCRE_SHUTDOWN_FAILURES times.
 */
int ocre_local_shut_down(struct local *local, bool force);

#endif /* OCRE_LOCAL_H */
