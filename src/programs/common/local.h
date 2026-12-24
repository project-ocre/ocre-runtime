/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LOCAL_H
#define OCRE_LOCAL_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include <ocre/ipc/protocol.h>

/*
 * Serves the requests for the containers of a working directory. If the container has a process, it gets the request.
 * If not, the container is not running, and all that there is to know about it is in its directory.
 *
 * Any number of processes can use the same directory at the same time.
 */

struct local;

/**
 * @brief Open a working directory, and create it if needed
 *
 * @param workdir The working directory. NULL for the default one.
 * @param shared True if others can also open it at the same time, if they allow the same. If not, this also removes
 * what is left of the containers that were not completely created or removed.
 */
struct local *ocre_local_open(const char *workdir, bool shared);

void ocre_local_close(struct local *local);

/**
 * @brief Allow others to open the working directory. This can be used while they do.
 */
void ocre_local_unlock(struct local *local);

/**
 * @brief Serve a request
 *
 * @param fds File descriptors for the request
 * @param client Socket of who sent the request. If it is disconnected while waiting for the container, give up. This
 * also kills a container that is not detached, if the request was to start it. Negative if there is no such socket.
 * @param[out] response The response. Should be cleared with ocre_ipc_response_clear(), even on failure.
 *
 * @return 0 if there is a response, even if it reports an error. Negative otherwise.
 */
int ocre_local_call(struct local *local, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		    int client, struct ocre_ipc_response *response);

/**
 * @brief Kill a container because the daemon is stopping, and not because the user wants it. It does not start again.
 *
 * If the container is still starting, it cannot be killed yet.
 *
 * @return True if there is still a process for the container. Try again until there is none.
 */
bool ocre_local_shut_down(struct local *local, const char *id);

/**
 * @brief Get the process of a container
 *
 * @return The PID, or negative if there is none
 */
pid_t ocre_local_get_process(struct local *local, const char *id);

#endif /* OCRE_LOCAL_H */
