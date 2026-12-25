/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/ipc/transport.h>

#include "connection.h"

/** Environment variable with the path of the control socket of the daemon */
#define SOCKET_PATH_ENV "OCRE_SOCKET"

struct connection {
	char *socket_path;
};

static bool verbose;

struct connection *ocre_connection_open(const char *workdir)
{
	/* The working directory is set by the daemon */

	(void)workdir;

	const char *socket_path = getenv(SOCKET_PATH_ENV);
	if (!socket_path || socket_path[0] == '\0') {
		socket_path = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	struct connection *connection = malloc(sizeof(struct connection));
	if (!connection || !(connection->socket_path = strdup(socket_path))) {
		fprintf(stderr, "Failed to allocate memory for socket path\n");
		free(connection);
		return NULL;
	}

	return connection;
}

void ocre_connection_close(struct connection *connection)
{
	free(connection->socket_path);
	free(connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_request *request, const int *fds,
			 size_t fd_count, struct ocre_ipc_response *response)
{
	if (verbose) {
		fprintf(stderr, "Request to '%s': %s (id=%s)\n", connection->socket_path,
			ocre_ipc_strcommand(request->command), request->id ? request->id : "none");
	}

	int rc = ocre_ipc_call(connection->socket_path, request, fds, fd_count, response);

	if (verbose && !rc) {
		fprintf(stderr, "Response: %s (result=%d)\n", ocre_ipc_strerror(response->error), response->result);
	}

	return rc;
}

void ocre_connection_set_verbose(void)
{
	verbose = true;
}
