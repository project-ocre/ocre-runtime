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
#define POLL_INTERVAL_MS  50
#define LAST_INTERVAL_MS  500

/* For who cannot press Ctrl-C, for example with MCUmgr */
#define GIVE_UP_AFTER_MS  10000

/* There are none. But only this function reads the options in the same way in all the C libraries: it stops at the
 * first argument that is not an option, and it tells if a value is missing.
 */
static const struct option long_options[] = {
	{NULL, 0, NULL, 0},
};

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

/* This is also false if the container was removed by somebody else, or automatically */
static bool is_running(struct ocre_container *container)
{
	ocre_container_status_t status = ocre_container_get_status(container);

	return status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;
}

static bool is_cancelled(const struct ocre_shell_session *session)
{
	char data[16];

	/* This does not wait. On Linux, Ctrl-C ends the whole program instead. */

	return session->io->cancel >= 0 &&
	       (read(session->io->cancel, data, sizeof(data)) >= 0 || (errno != EAGAIN && errno != EINTR));
}

/* Returns 0 if it has ended, 1 if the user does not want to wait anymore, and negative if it takes too long */
static int wait_until_stopped(const struct ocre_shell_session *session, struct ocre_container *container,
			      int timeout_ms)
{
	int interval_ms = POLL_INTERVAL_MS;

	/* With a daemon, each look is a request. So look less often if it takes long. */

	while (is_running(container)) {
		if (is_cancelled(session)) {
			return 1;
		}

		if (timeout_ms <= 0) {
			return -1;
		}

		interval_ms = interval_ms < timeout_ms ? interval_ms : timeout_ms;
		usleep(interval_ms * 1000);
		timeout_ms -= interval_ms;
		interval_ms = 2 * interval_ms < LAST_INTERVAL_MS ? 2 * interval_ms : LAST_INTERVAL_MS;
	}

	return 0;
}

/* Wait until a container that was killed has ended. If it does not end, and the user does not want to wait anymore or
 * cannot tell it, returns what the command has to return, with a message for the user.
 */
static int wait_until_killed(const struct ocre_shell_session *session, struct ocre_container *container)
{
	for (int elapsed = 0; is_running(container); elapsed += POLL_INTERVAL_MS) {
		/* This can take forever, for example with an AOT image that never calls the system, if the containers
		 * are threads of this program
		 */

		const bool cancelled = is_cancelled(session);

		if (cancelled || (elapsed >= GIVE_UP_AFTER_MS && session->io->in < 0)) {
			ocre_shell_message(session, "Container '%s' was killed, but it has not ended yet\n",
					   ocre_container_get_id(container));
			return cancelled ? OCRE_SHELL_CANCELLED : -1;
		}

		usleep(POLL_INTERVAL_MS * 1000);
	}

	return 0;
}

/* A container that has ended can be about to start again, if it has a restart policy */
static bool can_end(struct ocre_container *container)
{
	ocre_container_status_t status = ocre_container_get_status(container);

	return status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED ||
	       status == OCRE_CONTAINER_STATUS_EXITED || status == OCRE_CONTAINER_STATUS_STOPPED;
}

int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	int seconds = DEFAULT_TIMEOUT_S;

	while ((opt = getopt_long(argc, argv, "+:t:", long_options, NULL)) != -1) {
		if (opt != 't') {
			/* There is no character for something that looks like a long option */

			const char short_form[] = {'-', (char)optopt, '\0'};

			ocre_shell_message(session,
					   opt == ':' ? "Option '%s' needs a value\n\n" : "Invalid option '%s'\n\n",
					   optopt > 0 ? short_form : argv[optind - 1]);
			return usage(session);
		}

		if (parse_timeout(optarg, &seconds)) {
			ocre_shell_message(session, "Invalid number of seconds: '%s'\n\n", optarg);
			return usage(session);
		}
	}

	if (argc - optind != 1) {
		ocre_shell_message(session, "'%s container stop' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[optind];

	struct ocre_container *container = ocre_shell_find_container(session, id);
	if (!container) {
		return -1;
	}

	if (!can_end(container) || ocre_container_stop(container)) {
		ocre_shell_message(session, "Container '%s' is not running\n", id);
		return -1;
	}

	int rc = wait_until_stopped(session, container, seconds * 1000);
	if (rc > 0) {
		/* It was already told to end, and nobody waits for it */

		return OCRE_SHELL_CANCELLED;
	}

	if (rc < 0) {
		/* If this fails, it has just ended */

		ocre_container_kill(container);

		rc = wait_until_killed(session, container);
		if (rc) {
			return rc;
		}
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

	if (!can_end(container) || ocre_container_kill(container)) {
		ocre_shell_message(session, "Container '%s' is not running\n", argv[1]);
		return -1;
	}

	const int rc = wait_until_killed(session, container);
	if (rc) {
		return rc;
	}

	ocre_shell_print(session, "%s\n", argv[1]);

	return 0;
}
