/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container wait CONTAINER\n", session->name);
	ocre_shell_message(session, "\nWaits for a container to exit.\n");
	return -1;
}

int ocre_shell_cmd_container_wait(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc == 2) {
		struct ocre_container *container = ocre_context_get_container_by_id(session->context, argv[1]);
		if (!container) {
			ocre_shell_message(session, "Failed to get container '%s'\n", argv[1]);
			return -1;
		}

		ocre_container_status_t status = ocre_container_get_status(container);
		if (status == OCRE_CONTAINER_STATUS_UNKNOWN || status == OCRE_CONTAINER_STATUS_CREATED) {
			ocre_shell_message(session, "Container '%s' has not started\n", argv[1]);
			return -1;
		}

		int exit_status;
		int rc = ocre_container_wait(container, &exit_status);
		if (rc) {
			ocre_shell_message(session, "Failed to wait for container '%s'\n", argv[1]);
			return -1;
		}

		/* Same as the POSIX shell and other container engines: 128 + signal if it was terminated */

		ocre_shell_print(session, "%d\n",
				 OCRE_WIFSIGNALED(exit_status) ? 128 + OCRE_WTERMSIG(exit_status)
							       : OCRE_WEXITSTATUS(exit_status));

		return rc;
	} else {
		ocre_shell_message(session, "'%s container wait' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	return 0;
}
