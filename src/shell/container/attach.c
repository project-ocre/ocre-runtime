/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <getopt.h>

#include <ocre/ocre.h>

#include "../command.h"

/* It cannot be a valid character */
#define OPTION_DETACH_KEYS 256

static const struct option long_options[] = {
	{"detach-keys", required_argument, NULL, OPTION_DETACH_KEYS},
	{NULL, 0, NULL, 0},
};

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container attach [options] CONTAINER\n", session->name);
	ocre_shell_message(session, "\nConnects to a container that is running.\n");
	ocre_shell_message(session, "\nCtrl-X, then D, leaves the container running. Ctrl-C kills it.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  --detach-keys KEYS       Keys to leave the container running, separated by\n");
	ocre_shell_message(session, "                           commas. The default is ctrl-x,d\n");
	return -1;
}

int ocre_shell_cmd_container_attach(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	const char *keys = NULL;

	while ((opt = getopt_long(argc, argv, "+:", long_options, NULL)) != -1) {
		if (opt == ':') {
			ocre_shell_message(session, "Option '--detach-keys' needs a value\n\n");
			return usage(session);
		}

		if (opt != OPTION_DETACH_KEYS) {
			/* There is no character for a long option */

			const char short_form[] = {'-', (char)optopt, '\0'};

			ocre_shell_message(session, "Invalid option '%s'\n\n",
					   optopt > 0 && optopt < OPTION_DETACH_KEYS ? short_form : argv[optind - 1]);
			return usage(session);
		}

		if (keys) {
			ocre_shell_message(session, "The keys to leave can be set only once\n\n");
			return usage(session);
		}

		keys = optarg;
	}

	if (keys && !*keys) {
		/* For the library, this has another meaning */

		ocre_shell_message(session, "The keys to leave cannot be empty\n");
		return -1;
	}

	if (argc - optind != 1) {
		ocre_shell_message(session, "'%s container attach' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[optind];

	if (session->io->in < 0) {
		ocre_shell_message(session, "It is not possible to attach to a container from here\n");
		return -1;
	}

	struct ocre_container *container = ocre_shell_find_container(session, id);
	if (!container) {
		return -1;
	}

	/* If it is not possible, there is only the reason */

	const ocre_container_status_t status = ocre_container_get_status(container);

	if (session->io->terminal &&
	    (status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED)) {
		ocre_shell_message(session, "Attached to '%s'. To leave it running, type %s. Ctrl-C kills it.\n", id,
				   keys ? keys : "Ctrl-X, then D");
	}

	struct ocre_error error;

	int rc = ocre_container_attach(container, session->io->in, session->io->out, session->io->err, keys, &error);
	if (rc < 0) {
		return ocre_shell_fail(session, "attach to container", &error);
	}

	if (rc > 0) {
		ocre_shell_message(session, "\nContainer '%s' is still running\n", id);
	}

	return 0;
}
