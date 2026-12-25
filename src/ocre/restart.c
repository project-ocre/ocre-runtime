/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "restart.h"

#define MIN_DELAY_MS	100
#define MAX_DELAY_MS	60000

/* If it runs for this long, then the next failure is a new problem */
#define RUNNING_WELL_MS 10000

#define ON_FAILURE	"on-failure"

int ocre_restart_parse(const char *string, struct restart *restart)
{
	*restart = (struct restart){.policy = RESTART_NO};

	if (!string || !strcmp(string, "no")) {
		return 0;
	}

	if (!strcmp(string, "always")) {
		restart->policy = RESTART_ALWAYS;
		return 0;
	}

	if (!strcmp(string, "unless-stopped")) {
		restart->policy = RESTART_UNLESS_STOPPED;
		return 0;
	}

	if (strncmp(string, ON_FAILURE, strlen(ON_FAILURE))) {
		return -1;
	}

	restart->policy = RESTART_ON_FAILURE;
	string += strlen(ON_FAILURE);

	if (string[0] == '\0') {
		return 0;
	}

	/* strtoul() accepts spaces and signs */

	if (string[0] != ':' || !isdigit((unsigned char)string[1])) {
		return -1;
	}

	char *end;

	errno = 0;
	unsigned long max_retries = strtoul(string + 1, &end, 10);
	if (errno || *end || max_retries > INT_MAX) {
		return -1;
	}

	restart->max_retries = max_retries;

	return 0;
}

bool ocre_restart_next(struct restart *restart, int exit_status, int64_t run_ms)
{
	if (restart->policy == RESTART_NO) {
		return false;
	}

	if (restart->policy == RESTART_ON_FAILURE &&
	    (!exit_status || (restart->max_retries && restart->retries >= restart->max_retries))) {
		return false;
	}

	if (run_ms >= RUNNING_WELL_MS || !restart->delay_ms) {
		restart->delay_ms = MIN_DELAY_MS;
	} else {
		restart->delay_ms = restart->delay_ms < MAX_DELAY_MS / 2 ? 2 * restart->delay_ms : MAX_DELAY_MS;
	}

	restart->retries++;

	return true;
}

bool ocre_restart_at_boot(const struct restart *restart, bool started, bool stopped)
{
	switch (restart->policy) {
		case RESTART_ALWAYS:
			return started;
		case RESTART_UNLESS_STOPPED:
			return started && !stopped;
		default:
			/* Even if it was running. This is the same as in Docker. */

			return false;
	}
}
