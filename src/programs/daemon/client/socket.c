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

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	/* The working directory is set by the daemon */

	(void)workdir;

	const char *socket_path = getenv(SOCKET_PATH_ENV);
	if (!socket_path || socket_path[0] == '\0') {
		socket_path = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	struct connection *connection = malloc(sizeof(struct connection));
	if (!connection || !(connection->socket_path = strdup(socket_path))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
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

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	if (verbose) {
		const char *id = ocre_ipc_get(request, "id");

		fprintf(stderr, "Request to '%s': %s (id=%s)\n", connection->socket_path,
			ocre_ipc_get_info(request->request)->name, id ? id : "none");
	}

	int rc = ocre_ipc_call(connection->socket_path, request, fds, wait, answer, error);

	if (verbose && !rc) {
		fprintf(stderr, "Response: %s\n", answer->error ? "error" : "ok");
	}

	return rc;
}

void ocre_connection_set_verbose(void)
{
	verbose = true;
}
