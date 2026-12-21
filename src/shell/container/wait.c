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
	fprintf(stderr, "Usage: %s container wait CONTAINER\n", argv0);
	fprintf(stderr, "\nWaits for a container to exit.\n");
	return -1;
}

int ocre_shell_cmd_container_wait(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	if (argc == 2) {
		struct ocre_container *container = ocre_context_get_container_by_id(ctx, argv[1]);
		if (!container) {
			fprintf(stderr, "Failed to get container '%s'\n", argv[1]);
			return -1;
		}

		ocre_container_status_t status = ocre_container_get_status(container);
		if (status == OCRE_CONTAINER_STATUS_UNKNOWN || status == OCRE_CONTAINER_STATUS_CREATED) {
			fprintf(stderr, "Container '%s' has not started\n", argv[1]);
			return -1;
		}

		int exit_status;
		int rc = ocre_container_wait(container, &exit_status);
		if (rc) {
			fprintf(stderr, "Failed to wait for container '%s'\n", argv[1]);
			return -1;
		}

		/* Same as the POSIX shell and other container engines: 128 + signal if it was terminated */

		fprintf(stdout, "%d\n",
			OCRE_WIFSIGNALED(exit_status) ? 128 + OCRE_WTERMSIG(exit_status)
						      : OCRE_WEXITSTATUS(exit_status));

		return rc;
	} else {
		fprintf(stderr, "'%s container wait' requires exactly one argument\n\n", argv0);
		return usage(argv0);
	}

	return 0;
}
