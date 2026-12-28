/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* For NuttX, which is only a server in the network */

#include <ocre/ipc/remote.h>

int ocre_ipc_remote_call(const struct ocre_ipc_address *address, const char *key_file,
			 const struct ocre_ipc_message *request, const int *fds, struct ocre_ipc_wait *wait,
			 struct ocre_ipc_message *answer, struct ocre_error *error)
{
	(void)key_file;
	(void)request;
	(void)fds;
	(void)wait;

	*answer = (struct ocre_ipc_message){0};
	ocre_error_set(error, OCRE_ERROR_FAILED, "This system cannot connect to 'tcp://%s:%s'", address->host,
		       address->port);

	return -1;
}
