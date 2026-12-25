/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "command.h"

#include "image/ls.h"
#include "image/rm.h"
#include "image/pull.h"

static int print_usage(const struct ocre_shell_session *session, int argc, char **argv)
{
	ocre_shell_message(session, "Usage: %s image <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  ls        List images\n");
	ocre_shell_message(session, "  pull      Pull an image\n");
	ocre_shell_message(session, "  rm        Remove an image\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session, argc, argv);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},
	{"ls", ocre_shell_cmd_image_ls},
	{"pull", ocre_shell_cmd_image_pull},
	{"rm", ocre_shell_cmd_image_rm},
};

int ocre_shell_cmd_image(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session, argc, argv);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s image %s'\n\n", session->name, argv[1]);

	return print_usage(session, argc, argv);
}
