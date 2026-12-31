/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>

#include "../daemon/client/connection.h"

/* The server is in the same firmware, so there is nothing to choose */

#define SERVER_NAME "ocre"

/* Each command has its own, so no other thread uses it */
struct connection {
	int idle; /* The connection between two requests, or negative */
};

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	(void)workdir;

	struct connection *connection = malloc(sizeof(struct connection));

	if (connection) {
		connection->idle = -1;
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return connection;
}

bool ocre_connection_is_local(const struct connection *connection)
{
	(void)connection;

	return true;
}

bool ocre_connection_is_private(const struct connection *connection)
{
	(void)connection;

	return true;
}

void ocre_connection_close(struct connection *connection)
{
	if (connection->idle >= 0) {
		close(connection->idle);
	}

	free(connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	return ocre_ipc_call(SERVER_NAME, &connection->idle, request, fds, wait, answer, error);
}
