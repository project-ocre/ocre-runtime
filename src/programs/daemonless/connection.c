/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "../common/local.h"
#include "../daemon/client/connection.h"
#include "../daemon/ocred/server.h"

/* There is no daemon, so the client serves its own requests */

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	/* The messages go to the user, so only use them for errors, unless the user wants more. This is also for the
	 * processes of the containers.
	 */

	__ocre_log_level = 1;

	if (ocred_server_reserve_stdio()) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open '/dev/null'");
		return NULL;
	}

	return (struct connection *)ocre_local_open(workdir, true, error);
}

void ocre_connection_close(struct connection *connection)
{
	ocre_local_close((struct local *)connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	/* The answer tells what is wrong */

	(void)error;

	/* There is nothing to cancel: this is only for the ocre program, which ends at a signal */

	ocre_local_call((struct local *)connection, request, fds, -1, wait ? wait->mask : NULL, answer);

	return 0;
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

void ocre_connection_set_verbose(void)
{
	__ocre_log_level = CONFIG_OCRE_LOG_LEVEL_DEFAULT;
}
