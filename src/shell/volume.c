/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

struct listing {
	const struct ocre_shell_session *session;
	bool has_header;
};

static void print_header(struct listing *listing)
{
	if (!listing->has_header) {
		ocre_shell_print(listing->session, "NAME\n");
		listing->has_header = true;
	}
}

static void print_volume(void *arg, const char *name)
{
	struct listing *listing = arg;

	print_header(listing);
	ocre_shell_print(listing->session, "%s\n", name);
}

static void print_for_program(void *arg, const char *name)
{
	ocre_shell_print(arg, "%s\n", name);
}

static int cmd_volume_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	bool porcelain = ocre_shell_take_porcelain(&argc, &argv);

	if (argc != 1) {
		ocre_shell_message(session, "'%s volume ls' does not take arguments\n\n", session->name);
		ocre_shell_message(session, "Usage: %s volume ls [--porcelain]\n", session->name);
		ocre_shell_message(session, "\nLists the volumes.\n");
		ocre_shell_message(session, "With '--porcelain', the output is for a program.\n");
		return -1;
	}

	struct listing listing = {.session = session};

	if (ocre_context_get_volumes(session->context, porcelain ? print_for_program : print_volume,
				     porcelain ? (void *)session : &listing)) {
		ocre_shell_message(session, "Failed to list volumes\n");
		return -1;
	}

	if (!porcelain) {
		print_header(&listing);
	}

	return 0;
}

struct search {
	const char *name;
	bool found;
};

static void compare_volume(void *arg, const char *name)
{
	struct search *search = arg;

	search->found = search->found || !strcmp(search->name, name);
}

static int cmd_volume_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc != 2) {
		ocre_shell_message(session, "'%s volume rm' requires exactly one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s volume rm VOLUME\n", session->name);
		ocre_shell_message(session, "\nRemoves a volume and all the files in it.\n");
		return -1;
	}

	if (!ocre_shell_check_name(session, "volume name", argv[1])) {
		return -1;
	}

	struct search search = {.name = argv[1]};

	if (ocre_context_get_volumes(session->context, compare_volume, &search)) {
		ocre_shell_message(session, "Failed to list volumes\n");
		return -1;
	}

	if (!search.found) {
		ocre_shell_message(session, "Volume '%s' does not exist\n", argv[1]);
		return -1;
	}

	int rc = ocre_context_remove_volume(session->context, argv[1]);
	if (rc > 0) {
		ocre_shell_message(session, "Volume '%s' is used by a container. Remove the container first.\n",
				   argv[1]);
	} else if (rc) {
		ocre_shell_message(session, "Failed to remove volume '%s'\n", argv[1]);
	}

	return rc ? -1 : 0;
}

static int print_usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s volume <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  ls        List volumes\n");
	ocre_shell_message(session, "  rm        Remove a volume\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},
	{"ls", cmd_volume_ls},
	{"rm", cmd_volume_rm},
};

int ocre_shell_cmd_volume(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s volume %s'\n\n", session->name, argv[1]);

	return print_usage(session);
}
