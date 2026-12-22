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

#include <ocre/shell/shell.h>

/* The client library prints the messages that it exchanges with the daemon */
static void enable_verbose(void)
{
	setenv("OCRE_VERBOSE", "1", 1);
}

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
		return -1;
	}

	/* Create a context */

	struct ocre_context *context = ocre_create_context(NULL);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context\n");
		ocre_deinitialize();
		return -1;
	}

	ocre_shell_set_verbose_callback(enable_verbose);
	ocre_shell_set_mode("daemon");

	int ret = ocre_shell(context, argc, argv);

	ocre_destroy_context(context);
	ocre_deinitialize();

	return ret;
}
