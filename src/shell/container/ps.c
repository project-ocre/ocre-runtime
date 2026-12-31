/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <getopt.h>

#include <ocre/ocre.h>

#include "../command.h"

static const char *const container_statuses[] = {"UNKNOWN", "CREATED", "RUNNING", "PAUSED",
						 "EXITED",  "STOPPED", "ERROR"};

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container ps [-a] [--porcelain] [CONTAINER]\n", session->name);
	ocre_shell_message(session, "\nList containers in Ocre context.\n");
	ocre_shell_message(session, "With '--porcelain', the output is for a program.\n");
	ocre_shell_message(session, "'-a' and '--all' change nothing, because it always lists all of them.\n");
	return -1;
}

static void header(const struct ocre_shell_session *session)
{
	ocre_shell_print(session, "ID\tSTATUS\tIMAGE\n");
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static void print_container(void *arg, const struct ocre_container_info *info)
{
	ocre_shell_print(arg, "%s\t%s\t%s\n", info->id, container_statuses[info->status], info->image);
}

/* Without the container, there is only a message */
static void print_only_container(void *arg, const struct ocre_container_info *info)
{
	header(arg);
	print_container(arg, info);
}

static void print_for_program(void *arg, const struct ocre_container_info *info)
{
	ocre_shell_print(arg, "%s\t%s\t%s\t%d\n", info->id, container_statuses[info->status], info->image,
			 info->detached);
}

int ocre_shell_cmd_container_ps(const struct ocre_shell_session *session, int argc, char **argv)
{
	/* Many people type it, because Docker needs it for the ones that do not run */

	static const struct option long_options[] = {
		{"all", no_argument, NULL, 'a'},
		{"porcelain", no_argument, NULL, 'p'},
		{NULL, 0, NULL, 0},
	};

	/* The session is only const because the commands do not change it */

	void *arg = (void *)session;
	int opt;
	struct ocre_error error;
	bool porcelain = false;
	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:a", long_options)) != -1) {
		if (opt == 'p') {
			porcelain = true;
		} else if (opt != 'a') {
			ocre_shell_invalid_option(session, &given, opt, argv, long_options);
			return usage(session);
		}
	}

	if (argc - given.index > 1) {
		ocre_shell_message(session, "'%s container ps' requires at most one argument\n\n", session->name);
		return usage(session);
	}

	if (given.index < argc) {
		if (ocre_context_get_containers(session->context, argv[given.index],
						porcelain ? print_for_program : print_only_container, arg, &error)) {
			return ocre_shell_fail(session, "get container", &error);
		}

		return 0;
	}

	if (!porcelain) {
		header(session);
	}

	if (ocre_context_get_containers(session->context, NULL, porcelain ? print_for_program : print_container, arg,
					&error)) {
		return ocre_shell_fail(session, "list containers", &error);
	}

	return 0;
}
