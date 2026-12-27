/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include <ocre/ipc/transport.h>
#include <ocre/shell/shell.h>

#include "client/connection.h"

int main(int argc, char *argv[])
{
	/* This option only makes sense for the client, so the shell does not know about it */

	if (argc > 1 && !strcmp(argv[1], "-H")) {
		if (argc < 3 || argv[2][0] == '\0') {
			fprintf(stderr, "Usage: %s [-H SOCKET_PATH] [-v] <COMMAND>\n", argv[0]);
			return 1;
		}

		if (setenv("OCRE_SOCKET", argv[2], 1)) {
			perror("setenv");
			return 1;
		}

		argv[2] = argv[0];
		argv += 2;
		argc -= 2;
	}

	/* Initialize Ocre */

	if (ocre_initialize(NULL)) {
		return 1;
	}

	/* Create a context */

	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(NULL, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return 1;
	}

	const struct ocre_shell_io io = {.in = STDIN_FILENO,
					 .cancel = -1,
					 .terminal = isatty(STDIN_FILENO),
					 .out = STDOUT_FILENO,
					 .err = STDERR_FILENO,
					 .mode = "daemon",
					 .set_verbose = ocre_connection_set_verbose};

	int ret = ocre_shell(context, &io, argc, argv);

	/* What is only in this program */

	if (argc < 2 || !strcmp(argv[1], "help")) {
		fprintf(stderr, "\nWith a daemon:\n");
		fprintf(stderr, "  -H SOCKET_PATH  Control socket of the daemon (default: %s).\n",
			OCRE_IPC_DEFAULT_SOCKET_PATH);
		fprintf(stderr, "                  It must be the first option. OCRE_SOCKET does the same\n");
	}

	ocre_destroy_context(context);
	ocre_deinitialize();

	return ret;
}
