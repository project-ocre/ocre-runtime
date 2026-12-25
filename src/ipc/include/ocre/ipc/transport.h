/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_TRANSPORT_H
#define OCRE_IPC_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <sys/un.h>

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
int ocre_ipc_send(int socket, const uint8_t *data, size_t len, const int *fds, size_t fd_count);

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
ssize_t ocre_ipc_receive(int socket, uint8_t *buffer, size_t size, int *fds, size_t *fd_count);

/**
 * @brief Send a request to a connected socket and wait for the response
 *
 * It fails if the other end is not run by the same user or root.
 *
 * @param socket The socket. It is not closed.
 * @param request The request
 * @param fds File descriptors to be sent along. Can be NULL.
 * @param fd_count Number of file descriptors to be sent
 * @param client Give up if this other socket is disconnected before the response. Negative to always wait.
 * @param[out] response The response. Should be cleared with ocre_ipc_response_clear(), even on failure.
 *
 * @return 0 if a response was received, even if it reports an error. 1 if the other end was closed before that, without
 * any message for the user. Negative otherwise.
 */
int ocre_ipc_exchange(int socket, const struct ocre_ipc_request *request, const int *fds, size_t fd_count, int client,
		      struct ocre_ipc_response *response);

/**
 * @brief Send a request to the daemon and wait for the response
 *
 * Besides the same user and root, at OCRE_IPC_DEFAULT_SOCKET_PATH the daemon can also be run by the user that owns the
 * directory of the socket. In the packages, only root can create this directory.
 *
 * @param path Path of the control socket
 * @param request The request
 * @param fds File descriptors to be sent to the daemon. Can be NULL.
 * @param fd_count Number of file descriptors to be sent
 * @param[out] response The response. Should be cleared with ocre_ipc_response_clear(), even on failure.
 *
 * @return 0 if a response was received, even if it reports an error. Negative otherwise.
 */
int ocre_ipc_call(const char *path, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		  struct ocre_ipc_response *response);

#endif /* OCRE_IPC_TRANSPORT_H */
