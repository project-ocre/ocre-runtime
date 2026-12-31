/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_TRANSPORT_H
#define OCRE_IPC_TRANSPORT_H

#include <signal.h>
#include <stdbool.h>

#include <ocre/error.h>
#include <ocre/ipc/protocol.h>

/** Path of the control socket, if nothing else is specified */
#ifndef OCRE_IPC_DEFAULT_SOCKET_PATH
#define OCRE_IPC_DEFAULT_SOCKET_PATH "/tmp/ocre.sock"
#endif

/**
 * @brief Send a request to a connected socket and wait for the answer
 *
 * It fails if the other end is not run by the same user or root.
 *
 * @param socket The socket. It is not closed.
 * @param request The request
 * @param fds OCRE_IPC_STDIO_COUNT file descriptors to be sent along, or NULL
 * @param client Give up if this other socket is disconnected before the answer. Negative to always wait.
 * @param mask The signals to block while waiting, as in ppoll(). One of the others ends the wait. NULL if none does.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(), even on failure.
 * @param error Why there is no answer. Check ocre_error_set().
 *
 * @return 0 if an answer was received, even if it reports an error. 1 if the other end was closed before that. Then the
 * error is not set. Negative otherwise.
 */
int ocre_ipc_exchange(int socket, const struct ocre_ipc_message *request, const int *fds, int client,
		      const sigset_t *mask, struct ocre_ipc_message *answer, struct ocre_error *error);

/**
 * @brief What can end the wait for an answer. Then the call fails, and the daemon sees that the client is gone.
 */
struct ocre_ipc_wait {
	/** The signals to block while waiting, as in ppoll(). One of the others ends the wait. NULL if none does. */
	const sigset_t *mask;

	/** A file descriptor that ends the wait when it can be read or is closed. Negative if there is none. */
	int cancel_fd;

	/** Set to true if it was the file descriptor */
	bool cancelled;
};

/**
 * @brief Send a request to the daemon and wait for the answer
 *
 * If the daemon has closed the connection of the last call before it has read this request, there is another try with a
 * new one. A request that the daemon could have read is never sent again.
 *
 * Besides the same user and root, at OCRE_IPC_DEFAULT_SOCKET_PATH the daemon can also be run by the user that owns the
 * directory of the socket. In the packages, only root can create this directory.
 *
 * @param path Path of the control socket
 * @param[in,out] idle The connection of the last call, or negative if there is none. After this, the one for the next
 * call, which should be closed when it is not needed anymore, or negative. NULL to use a connection only once.
 * @param request The request
 * @param fds OCRE_IPC_STDIO_COUNT file descriptors to be sent to the daemon, or NULL
 * @param wait What can end the wait for the answer. NULL if only the answer can.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(), even on failure.
 * @param error Why there is no answer. Check ocre_error_set(). It is not set if the wait was cancelled.
 *
 * @return 0 if an answer was received, even if it reports an error. Negative otherwise.
 */
int ocre_ipc_call(const char *path, int *idle, const struct ocre_ipc_message *request, const int *fds,
		  struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error);

#endif /* OCRE_IPC_TRANSPORT_H */
