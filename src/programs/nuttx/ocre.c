/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The command line for NuttX. It has the client library, so ocred does everything with the containers.
 *
 * There can be several of these programs at the same time, in different terminals. In a flat build, they would share
 * the global variables, so there are none.
 */

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/shell/shell.h>

int main(int argc, char *argv[])
{
	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(NULL, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		return EXIT_FAILURE;
	}

	const struct ocre_shell_io io = {
		.in = STDIN_FILENO,
		.cancel = -1,
		.prints = isatty(STDOUT_FILENO),
		.terminal = isatty(STDIN_FILENO),
		.out = STDOUT_FILENO,
		.err = STDERR_FILENO,
		.mode = "monolithic",
	};

	const int ret = ocre_shell(context, &io, argc, argv);

	ocre_destroy_context(context);

	return ret;
}
