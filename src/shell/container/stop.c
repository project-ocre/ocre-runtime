/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../command.h"

#define DEFAULT_TIMEOUT_S  10
#define POLL_INTERVAL_MS   50
#define CTRL_C		   0x03

/* A container that was killed usually ends at once. Until this time, what the user types is for the next command. */
#define INTERRUPT_AFTER_MS 1000

/* For who cannot press Ctrl-C, for example with MCUmgr */
#define GIVE_UP_AFTER_MS   10000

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

/* The container can be removed by somebody else, or automatically, so always look for it again */
static bool is_running(const struct ocre_shell_session *session, const char *id)
{
	struct ocre_container *container = ocre_context_get_container_by_id(session->context, id);
	if (!container) {
		return false;
	}

	ocre_container_status_t status = ocre_container_get_status(container);

	return status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;
}

static bool wait_until_stopped(const struct ocre_shell_session *session, const char *id, int timeout_ms)
{
	for (int elapsed = 0; is_running(session, id); elapsed += POLL_INTERVAL_MS) {
		if (elapsed >= timeout_ms) {
			return false;
		}

		usleep(POLL_INTERVAL_MS * 1000);
	}

	return true;
}

static bool is_interrupted(const struct ocre_shell_session *session)
{
	char keys[16];

	/* This does not wait. On Linux, Ctrl-C ends the whole program instead. */

	ssize_t len = session->io->interrupt >= 0 ? read(session->io->interrupt, keys, sizeof(keys)) : 0;

	if (len < 0) {
		/* The user could be gone */

		return errno != EAGAIN && errno != EINTR;
	}

	return len > 0 && memchr(keys, CTRL_C, len);
}

int ocre_shell_wait_until_killed(const struct ocre_shell_session *session, const char *id)
{
	for (int elapsed = 0; is_running(session, id); elapsed += POLL_INTERVAL_MS) {
		/* This can take forever, for example with an AOT image on Zephyr that never calls the system */

		if ((elapsed >= INTERRUPT_AFTER_MS && is_interrupted(session)) ||
		    (elapsed >= GIVE_UP_AFTER_MS && session->io->in < 0)) {
			ocre_shell_message(session, "Container '%s' was killed, but it has not ended yet\n", id);
			return -1;
		}

		usleep(POLL_INTERVAL_MS * 1000);
	}

	return 0;
}

int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv)
{
	int seconds = DEFAULT_TIMEOUT_S;

	if (argc == 4 && !strcmp(argv[1], "-t")) {
		if (parse_timeout(argv[2], &seconds)) {
			ocre_shell_message(session, "Invalid number of seconds: '%s'\n\n", argv[2]);
			return usage(session);
		}
	} else if (argc != 2 || argv[1][0] == '-') {
		ocre_shell_message(session, "'%s container stop' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	const char *id = argv[argc - 1];

	struct ocre_container *container = ocre_context_get_container_by_id(session->context, id);
	if (!container) {
		ocre_shell_message(session, "Failed to get container '%s'\n", id);
		return -1;
	}

	/* A stopped container can be about to start again, if it has a restart policy */

	ocre_container_status_t status = ocre_container_get_status(container);

	if ((status != OCRE_CONTAINER_STATUS_RUNNING && status != OCRE_CONTAINER_STATUS_PAUSED &&
	     status != OCRE_CONTAINER_STATUS_STOPPED) ||
	    ocre_container_stop(container)) {
		ocre_shell_message(session, "Container '%s' is not running\n", id);
		return -1;
	}

	if (!wait_until_stopped(session, id, seconds * 1000)) {
		container = ocre_context_get_container_by_id(session->context, id);

		/* If this fails, it has just ended */

		if (container) {
			ocre_container_kill(container);
		}

		if (ocre_shell_wait_until_killed(session, id)) {
			return -1;
		}
	}

	ocre_shell_print(session, "%s\n", id);

	return 0;
}
