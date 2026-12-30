/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CLIENT_CONNECTION_H
#define OCRE_CLIENT_CONNECTION_H

#include <stdbool.h>

#include <ocre/ipc/transport.h>

/**
 * @file
 * @brief Who serves the requests of the client
 *
 * Each program has its own implementation: it is either the daemon, or the working directory and the processes of the
 * containers in it.
 */

/** What a program needs to send requests */
struct connection;

/**
 * @brief Prepare to send requests
 *
 * @param workdir The working directory. NULL for the default one. The daemon has its own.
 * @param error Why it failed. Check ocre_error_set().
 *
 * @return The connection, or NULL on failure
 */
struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error);

/**
 * @brief Do not send requests anymore, and free what this needs. The containers are not changed.
 */
void ocre_connection_close(struct connection *connection);

/**
 * @brief Send a request and wait for the answer. Check ocre_ipc_call()
 */
int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error);

/**
 * @brief Tell if the containers run on this system, and use the files of the client directly
 */
bool ocre_connection_is_local(const struct connection *connection);

/** @brief Tell if nobody else in the network can read what goes through the connection, such as a password */
bool ocre_connection_is_private(const struct connection *connection);

/**
 * @brief From now on, write more messages to the standard error
 */
void ocre_connection_set_verbose(void);

#endif /* OCRE_CLIENT_CONNECTION_H */
