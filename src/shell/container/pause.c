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
	ocre_shell_message(session, "Usage: %s container pause CONTAINER\n", session->name);
	ocre_shell_message(session, "\nPauses a container in the Ocre context.\n");
	return -1;
}

int ocre_shell_cmd_container_pause(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc == 2) {
		struct ocre_container *container = ocre_context_get_container_by_id(session->context, argv[1]);
		if (!container) {
			ocre_shell_message(session, "Failed to get container '%s'\n", argv[1]);
			return -1;
		}

		if (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
			ocre_shell_message(session, "Container '%s' is not running\n", argv[1]);
			return -1;
		}

		if (ocre_container_pause(container)) {
			ocre_shell_message(session, "Failed to pause container '%s'\n", argv[1]);
			return -1;
		}

		ocre_shell_print(session, "%s\n", argv[1]);

		return 0;
	} else {
		ocre_shell_message(session, "'%s container pause' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	return 0;
}
