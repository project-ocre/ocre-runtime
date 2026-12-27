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
#include <stddef.h>
#include <sys/types.h>
#include <sys/un.h>

#include <ocre/error.h>
#include <ocre/ipc/protocol.h>

/** Path of the control socket, if nothing else is specified */
#ifndef OCRE_IPC_DEFAULT_SOCKET_PATH
#define OCRE_IPC_DEFAULT_SOCKET_PATH "/tmp/ocre.sock"
#endif

/**
 * @brief Set an UNIX domain socket address
 *
 * @return 0 on success, negative if the path is empty or does not fit in the address
 */
int ocre_ipc_address(const char *path, struct sockaddr_un *address);

/**
 * @brief Connect to the control socket of the daemon
 *
 * @return The socket, or negative on failure. In this case errno is set.
 */
int ocre_ipc_connect(const char *path);

/**
 * @brief Send all the bytes, and the file descriptors along with the first one
 *
 * @return 0 on success, negative on failure. In this case errno is set.
 */
int ocre_ipc_send(int socket, const void *data, size_t len, const int *fds, size_t fd_count);

/**
 * @brief Receive available bytes and file descriptors
 *
 * The received file descriptors are appended to the fds array. If there are too many, the extra ones are
 * closed and it fails with EPROTO. The ones in the array must be closed by the caller, even if it fails.
 *
 * @param socket The socket
 * @param buffer Where to store the received bytes
 * @param size Size of the buffer
 * @param fds Array of OCRE_IPC_STDIO_COUNT elements
 * @param[in,out] fd_count Number of file descriptors in the array
 *
 * @return Same as recv(). If there are too many file descriptors, negative, and errno is EPROTO.
 */
ssize_t ocre_ipc_receive(int socket, void *buffer, size_t size, int *fds, size_t *fd_count);

/**
 * @brief Send a request to a connected socket and wait for the answer
 *
 * It fails if the other end is not run by the same user or root.
 *
 * @param socket The socket. It is not closed.
 * @param request The request
 * @param fds OCRE_IPC_STDIO_COUNT file descriptors to be sent along, or NULL
 * @param client Give up if this other socket is disconnected before the answer. Negative to always wait.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(), even on failure.
 * @param error Why there is no answer. Check ocre_error_set().
 *
 * @return 0 if an answer was received, even if it reports an error. 1 if the other end was closed before that. Then the
 * error is not set. Negative otherwise.
 */
int ocre_ipc_exchange(int socket, const struct ocre_ipc_message *request, const int *fds, int client,
		      struct ocre_ipc_message *answer, struct ocre_error *error);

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
 * Besides the same user and root, at OCRE_IPC_DEFAULT_SOCKET_PATH the daemon can also be run by the user that owns the
 * directory of the socket. In the packages, only root can create this directory.
 *
 * @param path Path of the control socket
 * @param request The request
 * @param fds OCRE_IPC_STDIO_COUNT file descriptors to be sent to the daemon, or NULL
 * @param wait What can end the wait for the answer. NULL if only the answer can.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(), even on failure.
 * @param error Why there is no answer. Check ocre_error_set(). It is not set if the wait was cancelled.
 *
 * @return 0 if an answer was received, even if it reports an error. Negative otherwise.
 */
int ocre_ipc_call(const char *path, const struct ocre_ipc_message *request, const int *fds, struct ocre_ipc_wait *wait,
		  struct ocre_ipc_message *answer, struct ocre_error *error);

#endif /* OCRE_IPC_TRANSPORT_H */
