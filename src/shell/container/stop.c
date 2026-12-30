/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../command.h"

#define DEFAULT_TIMEOUT_S 10

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container stop [-t SECONDS] CONTAINER\n", session->name);
	ocre_shell_message(session, "\nAsks a container to end, and kills it if it takes too long.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -t SECONDS  How long to wait before it is killed (default: %d)\n",
			   DEFAULT_TIMEOUT_S);
	return -1;
}

static int parse_timeout(const char *text, int *seconds)
{
	char *end;

	errno = 0;
	long value = strtol(text, &end, 10);

	/* It has to fit in milliseconds */

	if (errno || end == text || *end || value < 0 || value > INT_MAX / 1000) {
		return -1;
	}

	*seconds = (int)value;

	return 0;
}

int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	int seconds = DEFAULT_TIMEOUT_S;

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:t:", NULL)) != -1) {
		if (opt != 't') {
			ocre_shell_invalid_option(session, &given, opt, argv, NULL);
			return usage(session);
		}

		if (parse_timeout(given.value, &seconds)) {
			ocre_shell_message(session, "Invalid number of seconds: '%s'\n\n", given.value);
			return usage(session);
		}
	}

	if (argc - given.index != 1) {
		ocre_shell_message(session, "'%s container stop' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[given.index];

	struct ocre_container *container = ocre_shell_find_container(session, id);
	if (!container) {
		return -1;
	}

	struct ocre_error error;

	const int rc = ocre_container_stop_and_wait(container, seconds * 1000, session->io->cancel, &error);

	if (rc > 0) {
		/* It was already told to end, and nobody waits for it */

		return OCRE_SHELL_CANCELLED;
	}

	if (rc) {
		return ocre_shell_fail(session, "stop container", &error);
	}

	ocre_shell_print(session, "%s\n", id);

	return 0;
}

int ocre_shell_cmd_container_kill(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc != 2) {
		ocre_shell_message(session, "'%s container kill' requires exactly one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s container kill CONTAINER\n", session->name);
		ocre_shell_message(session, "\nKills a container in the Ocre context, and waits until it has ended.\n");
		return -1;
	}

	struct ocre_container *container = ocre_shell_find_container(session, argv[1]);
	if (!container) {
		return -1;
	}

	struct ocre_error error;

	const int rc = ocre_container_kill_and_wait(container, session->io->cancel, &error);

	if (rc > 0) {
		ocre_shell_message(session, "Container '%s' was killed, but it has not ended yet\n", argv[1]);
		return OCRE_SHELL_CANCELLED;
	}

	if (rc) {
		return ocre_shell_fail(session, "kill container", &error);
	}

	ocre_shell_print(session, "%s\n", argv[1]);

	return 0;
}
