/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ipc/transport.h>

#include "../daemon/client/connection.h"

/* The server is in the same firmware, so there is nothing to choose */

#define SERVER_NAME "ocre"

struct connection {
	char unused;
};

static struct connection server;

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	(void)workdir;
	(void)error;

	return &server;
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
	(void)connection;
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	(void)connection;

	return ocre_ipc_call(SERVER_NAME, request, fds, wait, answer, error);
}
