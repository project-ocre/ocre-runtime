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

#include <ocre/ipc/address.h>
#include <ocre/ipc/remote.h>
#include <ocre/ipc/transport.h>

#include "connection.h"

/** Environment variable with the address of the daemon */
#define ADDRESS_ENV	      "OCRE_SOCKET"

/** Environment variable to connect to a TCP address without a key. Its value is 1. */
#define ALLOW_WITHOUT_KEY_ENV "OCRE_ALLOW_TCP_WITHOUT_KEY"

/** Environment variable with the path of the file with our key, for a TCP address */
#define KEY_FILE_ENV	      "OCRE_KEY_FILE"

struct connection {
	char *key_file; /**< NULL if there is none */
	char *text;	/**< The address, as the user has written it */
	struct ocre_ipc_address address;
};

static bool verbose;

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	/* The working directory is set by the daemon */

	(void)workdir;

	const char *key_file = getenv(KEY_FILE_ENV);
	const char *allow = getenv(ALLOW_WITHOUT_KEY_ENV);
	const char *text = getenv(ADDRESS_ENV);
	if (!text || text[0] == '\0') {
		text = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	struct connection *connection = calloc(1, sizeof(struct connection));
	if (!connection || !(connection->text = strdup(text))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		free(connection);
		return NULL;
	}

	if (ocre_ipc_address_parse(connection->text, &connection->address, error)) {
		ocre_connection_close(connection);
		return NULL;
	}

	if (!connection->address.path && key_file && key_file[0] != '\0') {
		connection->key_file = strdup(key_file);

		if (!connection->key_file) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			ocre_connection_close(connection);
			return NULL;
		}

		return connection;
	}

	if (!connection->address.path && !ocre_ipc_address_is_loopback(&connection->address) &&
	    (!allow || strcmp(allow, "1"))) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Everybody in the network could read and change what goes to '%s'. Use -K KEY_FILE. If "
			       "you do not want a key, use --allow-tcp-without-key",
			       text);
		ocre_connection_close(connection);
		return NULL;
	}

	return connection;
}

void ocre_connection_close(struct connection *connection)
{
	free(connection->key_file);
	free(connection->text);
	free(connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	if (verbose) {
		const char *id = ocre_ipc_get(request, "id");

		fprintf(stderr, "Request to '%s': %s (id=%s)\n", connection->text,
			ocre_ipc_get_info(request->request)->name, id ? id : "none");
	}

	const char *path = connection->address.path;
	const int rc = path ? ocre_ipc_call(path, request, fds, wait, answer, error)
			    : ocre_ipc_remote_call(&connection->address, connection->key_file, request, fds, wait,
						   answer, error);

	if (verbose && !rc) {
		fprintf(stderr, "Response: %s\n", answer->error ? "error" : "ok");
	}

	return rc;
}

bool ocre_connection_is_private(const struct connection *connection)
{
	return connection->address.path || connection->key_file || ocre_ipc_address_is_loopback(&connection->address);
}

bool ocre_connection_is_local(const struct connection *connection)
{
	return connection->address.path != NULL;
}

void ocre_connection_set_verbose(void)
{
	verbose = true;
}
