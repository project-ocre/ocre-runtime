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

struct connection *ocre_connection_open(const char *workdir)
{
	/* The messages go to the user, so only use them for errors, unless the user wants more. This is also for the
	 * processes of the containers.
	 */

	__ocre_log_level = 1;

	return ocred_server_reserve_stdio() ? NULL : (struct connection *)ocre_local_open(workdir, true);
}

void ocre_connection_close(struct connection *connection)
{
	ocre_local_close((struct local *)connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 const sigset_t *wait_mask, struct ocre_ipc_message *answer)
{
	ocre_local_call((struct local *)connection, request, fds, -1, wait_mask, answer);

	return 0;
}

void ocre_connection_set_verbose(void)
{
	__ocre_log_level = CONFIG_OCRE_LOG_LEVEL_DEFAULT;
}
