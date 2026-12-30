/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include <ocre/ipc/transport.h>
#include <ocre/shell/shell.h>

#include "client/connection.h"

/* These options only make sense for the client, so the shell does not know about them. Each one can be there once. The
 * shell refuses the others. Returns how many arguments they have, or negative if a value is missing.
 */
static int read_options(int argc, char **argv)
{
	int i = 1;
	const char *address = NULL;
	const char *key_file = NULL;
	bool allow = false;

	while (i < argc) {
		const char **value = !strcmp(argv[i], "-H") ? &address : !strcmp(argv[i], "-K") ? &key_file : NULL;

		if (!allow && !strcmp(argv[i], "--allow-tcp-without-key")) {
			allow = true;
			i++;
			continue;
		}

		if (!value || *value) {
			break;
		}

		if (i + 1 == argc || argv[i + 1][0] == '\0') {
			return -1;
		}

		*value = argv[i + 1];
		i += 2;
	}

	if ((address && setenv("OCRE_SOCKET", address, 1)) || (key_file && setenv("OCRE_KEY_FILE", key_file, 1)) ||
	    (allow && setenv("OCRE_ALLOW_TCP_WITHOUT_KEY", "1", 1))) {
		perror("setenv");
		exit(1);
	}

	return i - 1;
}

int main(int argc, char *argv[])
{
	const int count = read_options(argc, argv);

	if (count < 0) {
		fprintf(stderr, "Usage: %s [-H ADDRESS] [-K KEY_FILE] [--allow-tcp-without-key] [-v] <COMMAND>\n",
			argv[0]);
		return 1;
	}

	argv[count] = argv[0];
	argv += count;
	argc -= count;

	/* Initialize Ocre */

	if (ocre_initialize(NULL)) {
		return ocre_shell_get_failure(argc, argv);
	}

	/* Create a context */

	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(NULL, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return ocre_shell_get_failure(argc, argv);
	}

	const struct ocre_shell_io io = {.in = STDIN_FILENO,
					 .cancel = -1,
					 .prints = isatty(STDOUT_FILENO),
					 .terminal = isatty(STDIN_FILENO),
					 .out = STDOUT_FILENO,
					 .err = STDERR_FILENO,
					 .mode = "daemon",
					 .set_verbose = ocre_connection_set_verbose};

	int ret = ocre_shell(context, &io, argc, argv);

	/* What is only in this program */

	const char *command = ocre_shell_get_command(argc, argv);

	if (!command || !strcmp(command, "help")) {
		fprintf(stderr, "\nWith a daemon:\n");
		fprintf(stderr, "  -H ADDRESS                Where the daemon listens: unix://PATH, a path, or\n");
		fprintf(stderr, "                            tcp://HOST:PORT (default: %s).\n",
			OCRE_IPC_DEFAULT_SOCKET_PATH);
		fprintf(stderr, "                            OCRE_SOCKET does the same\n");
		fprintf(stderr,
			"  -K KEY_FILE               The file with your key for a tcp:// address. OCRE_KEY_FILE\n");
		fprintf(stderr, "                            does the same\n");
		fprintf(stderr,
			"  --allow-tcp-without-key   Use a tcp:// address of another system without encryption\n");
		fprintf(stderr, "These must be the first options.\n");
	}

	ocre_destroy_context(context);
	ocre_deinitialize();

	return ret;
}
