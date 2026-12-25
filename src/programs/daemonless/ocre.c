/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include <ocre/shell/shell.h>

#include "../daemon/client/connection.h"

int main(int argc, char *argv[])
{
	const char *workdir = NULL;

	/* The shell does not know about this option, because it uses an existing context */

	if (argc > 1 && !strcmp(argv[1], "-w")) {
		if (argc < 3 || argv[2][0] == '\0') {
			fprintf(stderr, "Usage: %s [-w WORKDIR] [-v] <COMMAND>\n", argv[0]);
			return 1;
		}

		workdir = argv[2];

		argv[2] = argv[0];
		argv += 2;
		argc -= 2;
	}

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize Ocre\n");
		return 1;
	}

	struct ocre_context *context = ocre_create_context(workdir);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context\n");
		ocre_deinitialize();
		return 1;
	}

	const struct ocre_shell_io io = {.in = STDIN_FILENO,
					 .interrupt = -1,
					 .terminal = isatty(STDIN_FILENO),
					 .out = STDOUT_FILENO,
					 .err = STDERR_FILENO,
					 .mode = "daemonless",
					 .set_verbose = ocre_connection_set_verbose};

	int rc = ocre_shell(context, &io, argc, argv);

	/* The containers are still in the working directory, and the detached ones are still running */

	ocre_destroy_context(context);
	ocre_deinitialize();

	return rc ? 1 : 0;
}
