/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "../command.h"
#include "ocre/ocre.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container rm CONTAINER\n", session->name);
	ocre_shell_message(session, "\nRemoves a stopped container from the Ocre context.\n");
	return -1;
}

int ocre_shell_cmd_container_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc == 2) {
		struct ocre_container *container = ocre_context_get_container_by_id(session->context, argv[1]);
		if (!container) {
			ocre_shell_message(session, "Failed to get container '%s'\n", argv[1]);
			return -1;
		}

		ocre_container_status_t status = ocre_container_get_status(container);
		if (status != OCRE_CONTAINER_STATUS_STOPPED && status != OCRE_CONTAINER_STATUS_CREATED &&
		    status != OCRE_CONTAINER_STATUS_ERROR) {
			ocre_shell_message(session, "Container '%s' is in use\n", argv[1]);
			return -1;
		}

		if (ocre_context_remove_container(session->context, container)) {
			ocre_shell_message(session, "Failed to remove container '%s'\n", argv[1]);
			return -1;
		}

		ocre_shell_print(session, "%s\n", argv[1]);

		return 0;
	} else {
		ocre_shell_message(session, "'%s container rm' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	return 0;
}
