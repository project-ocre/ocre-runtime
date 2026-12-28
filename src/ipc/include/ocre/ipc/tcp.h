/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_TCP_H
#define OCRE_IPC_TCP_H

#include <ocre/error.h>
#include <ocre/ipc/address.h>

/**
 * @brief Wait for clients on a TCP address
 *
 * @param[in,out] address If the port is zero, it is replaced by the one that the system has chosen
 * @param error Why it failed. Check ocre_error_set().
 *
 * @return A socket for accept() that does not block, or negative on failure
 */
int ocre_ipc_tcp_listen(struct ocre_ipc_address *address, struct ocre_error *error);

/**
 * @brief Prepare a connection, on both sides: small blocks are sent at once, and it ends if the other side is gone
 */
void ocre_ipc_tcp_prepare(int socket);

#endif /* OCRE_IPC_TCP_H */
