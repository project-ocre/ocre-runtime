/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s container kill CONTAINER\n", argv0);
	fprintf(stderr, "\nKills a container in the Ocre context.\n");
	return -1;
}

int ocre_shell_cmd_container_kill(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	if (argc == 2) {
		struct ocre_container *container = ocre_context_get_container_by_id(ctx, argv[1]);
		if (!container) {
			fprintf(stderr, "Failed to get container '%s'\n", argv[1]);
			return -1;
		}

		/* A stopped container can be about to start again, if it has a restart policy */

		ocre_container_status_t status = ocre_container_get_status(container);

		if ((status != OCRE_CONTAINER_STATUS_RUNNING && status != OCRE_CONTAINER_STATUS_STOPPED) ||
		    ocre_container_kill(container)) {
			fprintf(stderr, "Container '%s' is not running\n", argv[1]);
			return -1;
		}

		fprintf(stdout, "%s\n", argv[1]);

		return 0;
	} else {
		fprintf(stderr, "'%s container kill' requires exactly one argument\n\n", argv0);
		return usage(argv0);
	}

	return 0;
}
