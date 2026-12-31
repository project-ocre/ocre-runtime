/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_REMOTE_H
#define OCRE_IPC_REMOTE_H

#include <stdbool.h>

#include <ocre/error.h>
#include <ocre/ipc/address.h>
#include <ocre/ipc/protocol.h>
#include <ocre/ipc/transport.h>

/** A connection to a daemon in the network, between two requests */
struct ocre_ipc_remote;

/**
 * @brief Send a request to a daemon at a TCP address and wait for the answer
 *
 * The daemon cannot use the files, so they are read and written here until the answer comes. A connection is used again
 * in the same way as in ocre_ipc_call().
 *
 * @param address The TCP address
 * @param key_file The file with our key. NULL to connect without encryption.
 * @param[in,out] idle The connection of the last call, or NULL if there is none. After this, the one for the next call,
 * for ocre_ipc_remote_close(), or NULL.
 * @param request The request
 * @param fds OCRE_IPC_STDIO_COUNT file descriptors, or NULL
 * @param wait What can end the wait. NULL if only the answer can.
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(), even on failure.
 * @param error Why there is no answer. Check ocre_error_set(). It is not set if the wait was cancelled.
 *
 * @return 0 if an answer was received, even if it reports an error. Negative otherwise.
 */
int ocre_ipc_remote_call(const struct ocre_ipc_address *address, const char *key_file, struct ocre_ipc_remote **idle,
			 const struct ocre_ipc_message *request, const int *fds, struct ocre_ipc_wait *wait,
			 struct ocre_ipc_message *answer, struct ocre_error *error);

/**
 * @brief Close a connection that is not needed anymore
 *
 * @param remote The connection, or NULL
 * @param is_ours False if it belongs to the parent of this process. Then the daemon does not see that we close it.
 */
void ocre_ipc_remote_close(struct ocre_ipc_remote *remote, bool is_ours);

#endif /* OCRE_IPC_REMOTE_H */
