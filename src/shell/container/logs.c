/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container logs [options] CONTAINER\n", session->name);
	ocre_shell_message(session, "\nShows the output of a container.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -f                       Follows the output until the container stops\n");
	return -1;
}

int ocre_shell_cmd_container_logs(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	bool follow = false;

	while ((opt = getopt(argc, argv, "+f")) != -1) {
		if (opt != 'f') {
			ocre_shell_message(session, "Invalid option '-%c'\n", optopt);
			return usage(session);
		}

		follow = true;
	}

	if (argc - optind != 1) {
		ocre_shell_message(session, "'%s container logs' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[optind];

	if (follow && session->io->in < 0) {
		ocre_shell_message(session, "It is not possible to follow the logs from here\n");
		return -1;
	}

	struct ocre_container *container = ocre_context_get_container_by_id(session->context, id);
	if (!container) {
		ocre_shell_message(session, "Failed to get container '%s'\n", id);
		return -1;
	}

	if (ocre_container_logs(container, follow, session->io->interrupt, session->io->out, session->io->err)) {
		ocre_shell_message(session, "Failed to get the logs of container '%s'\n", id);
		return -1;
	}

	return 0;
}
