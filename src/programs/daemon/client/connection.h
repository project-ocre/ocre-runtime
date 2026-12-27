/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CLIENT_CONNECTION_H
#define OCRE_CLIENT_CONNECTION_H

#include <ocre/ipc/transport.h>

/*
 * Who serves the requests of the client. Each program has its own implementation: it is either the daemon, or the
 * working directory and the processes of the containers in it.
 */

struct connection;

/**
 * @brief Prepare to send requests
 *
 * @param workdir The working directory. NULL for the default one. The daemon has its own.
 * @param error Why it failed. Check ocre_error_set().
 */
struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error);

void ocre_connection_close(struct connection *connection);

/**
 * @brief Send a request and wait for the answer. Check ocre_ipc_call()
 */
int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error);

/**
 * @brief From now on, write more messages to the standard error
 */
void ocre_connection_set_verbose(void);

#endif /* OCRE_CLIENT_CONNECTION_H */
