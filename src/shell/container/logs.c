/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s container logs [options] CONTAINER\n", argv0);
	fprintf(stderr, "\nShows the output of a container.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -f                       Follows the output until the container stops\n");
	return -1;
}

int ocre_shell_cmd_container_logs(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	int opt;
	bool follow = false;

	while ((opt = getopt(argc, argv, "+f")) != -1) {
		if (opt != 'f') {
			fprintf(stderr, "Invalid option '-%c'\n", optopt);
			return usage(argv0);
		}

		follow = true;
	}

	if (argc - optind != 1) {
		fprintf(stderr, "'%s container logs' requires exactly one argument\n\n", argv0);
		return usage(argv0);
	}

	const char *id = argv[optind];

	struct ocre_container *container = ocre_context_get_container_by_id(ctx, id);
	if (!container) {
		fprintf(stderr, "Failed to get container '%s'\n", id);
		return -1;
	}

	if (ocre_container_logs(container, follow, STDOUT_FILENO, STDERR_FILENO)) {
		fprintf(stderr, "Failed to get the logs of container '%s'\n", id);
		return -1;
	}

	return 0;
}
