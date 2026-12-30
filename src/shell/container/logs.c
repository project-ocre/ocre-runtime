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

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:f", NULL)) != -1) {
		if (opt != 'f') {
			ocre_shell_invalid_option(session, &given, opt, argv, NULL);
			return usage(session);
		}

		follow = true;
	}

	if (argc - given.index != 1) {
		ocre_shell_message(session, "'%s container logs' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[given.index];

	if (follow && session->io->in < 0) {
		ocre_shell_message(session, "It is not possible to follow the logs from here\n");
		return -1;
	}

	struct ocre_container *container = ocre_shell_find_container(session, id);
	if (!container) {
		return -1;
	}

	struct ocre_error error;

	const int rc =
		ocre_container_logs(container, follow, session->io->cancel, session->io->out, session->io->err, &error);
	if (rc > 0) {
		return OCRE_SHELL_CANCELLED;
	}

	if (rc) {
		return ocre_shell_fail(session, "get the logs of container", &error);
	}

	return 0;
}
