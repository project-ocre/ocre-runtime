/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _POSIX_C_SOURCE 200809L

#include <getopt.h>
#include <limits.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>

#include <ocre/ocre.h>
#include <ocre/platform/getopt.h>

#include "command.h"

static int print_version(const struct ocre_shell_session *session, int argc, char **argv)
{
	ocre_shell_print(session, "Ocre version: %s\n", ocre_build_configuration.version);

	if (session->io->mode) {
		ocre_shell_print(session, "Mode: %s\n", session->io->mode);
	}

	ocre_shell_print(session, "Commit ID: %s\n", ocre_build_configuration.commit_id);
	ocre_shell_print(session, "Build information: %s\n", ocre_build_configuration.build_info);
	ocre_shell_print(session, "Build date: %s\n", ocre_build_configuration.build_date);

	return 0;
}

static int print_usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s [-v] <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -v        Verbose mode\n");

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  help      Display this help message\n");
	ocre_shell_message(session, "  version   Display version information\n");
	ocre_shell_message(session, "  image     Image manipulation commands\n");
	ocre_shell_message(session, "  volume    Volume management commands\n");
	ocre_shell_message(session, "  container Container management commands\n");
	ocre_shell_message(session, "  login     Save the user and the password for a registry\n");
	ocre_shell_message(session, "  logout    Remove them\n");

	ocre_shell_message(session, "\nShortcut Commands:\n");
	ocre_shell_message(session, "  attach    container attach\n");
	ocre_shell_message(session, "  logs      container logs\n");
	ocre_shell_message(session, "  ps        container ps\n");
	ocre_shell_message(session, "  create    container create\n");
	ocre_shell_message(session, "  run       container run\n");
	ocre_shell_message(session, "  start     container start\n");
	ocre_shell_message(session, "  stop      container stop\n");
	ocre_shell_message(session, "  wait      container wait\n");
	ocre_shell_message(session, "  kill      container kill\n");
	ocre_shell_message(session, "  pause     container pause\n");
	ocre_shell_message(session, "  unpause   container unpause\n");
	ocre_shell_message(session, "  rm        container rm\n");
	ocre_shell_message(session, "  images    image ls\n");
	ocre_shell_message(session, "  pull      image pull\n");
	ocre_shell_message(session, "  load      image load\n");
	ocre_shell_message(session, "  save      image save\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},
	{"version", print_version},
	{"image", ocre_shell_cmd_image},
	{"volume", ocre_shell_cmd_volume},
	{"container", ocre_shell_cmd_container},
	{"login", ocre_shell_cmd_login},
	{"logout", ocre_shell_cmd_logout},
};

/* Short forms. Each one is a command of a group. */
static const struct {
	const char *name;
	const char *command;
	int (*group)(const struct ocre_shell_session *session, int argc, char **argv);
} shortcuts[] = {
	{"logs", "logs", ocre_shell_cmd_container},	  //
	{"ps", "ps", ocre_shell_cmd_container},		  //
	{"create", "create", ocre_shell_cmd_container},	  //
	{"run", "run", ocre_shell_cmd_container},	  //
	{"start", "start", ocre_shell_cmd_container},	  //
	{"stop", "stop", ocre_shell_cmd_container},	  //
	{"attach", "attach", ocre_shell_cmd_container},	  //
	{"kill", "kill", ocre_shell_cmd_container},	  //
	{"wait", "wait", ocre_shell_cmd_container},	  //
	{"pause", "pause", ocre_shell_cmd_container},	  //
	{"unpause", "unpause", ocre_shell_cmd_container}, //
	{"rm", "rm", ocre_shell_cmd_container},		  //
	{"images", "ls", ocre_shell_cmd_image},		  //
	{"pull", "pull", ocre_shell_cmd_image},		  //
	{"load", "load", ocre_shell_cmd_image},		  //
	{"save", "save", ocre_shell_cmd_image},		  //
};

struct ocre_container *ocre_shell_find_container(const struct ocre_shell_session *session, const char *id)
{
	struct ocre_error error;

	ocre_container_release(*session->held);
	*session->held = NULL;

	struct ocre_container *container = ocre_context_get_container_by_id(session->context, id, &error);

	if (container && !ocre_context_hold_container(session->context, container)) {
		*session->held = container;

		/* In the meantime, it could have been replaced by another one with the same address */

		if (!strcmp(ocre_container_get_id(container), id)) {
			return container;
		}
	}

	/* If it was removed just now, there is no error yet */

	ocre_error_set(&error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
	ocre_shell_fail(session, "get container", &error);

	return NULL;
}

bool ocre_shell_check_name(const struct ocre_shell_session *session, const char *kind, const char *name)
{
	if (ocre_is_valid_name(name)) {
		return true;
	}

	ocre_shell_message(session,
			   "Invalid characters in %s '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and cannot "
			   "start with '.' or '-'\n",
			   kind, name);

	return false;
}

/* An argument such as --all=yes, if the option has no value */
static bool has_unwanted_value(const char *argument, const struct option *long_options)
{
	const char *name = argument + strlen("--");
	const size_t len = strcspn(name, "=");

	for (; name[len] && long_options && long_options->name; long_options++) {
		if (long_options->has_arg == no_argument && !strncmp(long_options->name, name, len)) {
			return true;
		}
	}

	return false;
}

int ocre_shell_next_option(struct ocre_shell_options *options, int argc, char **argv, const char *letters,
			   const struct option *long_options)
{
	static const struct option none[] = {{NULL, 0, NULL, 0}};

	/* Only this one reads the options in the same way in all the C libraries: it stops at the first argument that
	 * is not an option, and it tells which one is wrong, also if it is a long one.
	 */

	const int opt = getopt_long(argc, argv, letters, long_options ? long_options : none, NULL);

	ocre_platform_getopt_get(&options->index, &options->value, &options->unknown);

	return opt;
}

void ocre_shell_invalid_option(const struct ocre_shell_session *session, const struct ocre_shell_options *options,
			       int opt, char *const *argv, const struct option *long_options)
{
	const int index = options->index;
	const int unknown = options->unknown;

	/* A long option has a value from another command, or none */

	const char short_form[] = {'-', (char)unknown, '\0'};
	const char *last = argv[index - 1];

	/* After an option such as -x in -xy, the next argument is still this one */

	const char *next = argv[index];
	const char *option = unknown > 0 && next && next[0] == '-' && next[1] != '-' ? strchr(next, unknown) : NULL;
	const bool is_inside = option && option[1];
	const bool is_long =
		unknown <= 0 || unknown > CHAR_MAX ||
		(!strncmp(last, "--", strlen("--")) && (!is_inside || has_unwanted_value(last, long_options)));

	ocre_shell_message(session, opt == ':' ? "Option '%s' needs a value\n\n" : "Invalid option '%s'\n\n",
			   is_long ? last : short_form);
}

/* Run a command, or a command of a group. Returns what the user gets as the exit status. */
static int run(const struct ocre_shell_session *session, int (*func)(const struct ocre_shell_session *, int, char **),
	       int argc, char **argv)
{
	/* Forget the previous command, if there was one in this program. With 1, some libraries would continue in the
	 * middle of its options. The commands tell the user what is wrong with an option, and not the C library.
	 */

	optind = 0;
	opterr = 0;

	int rc = func(session, argc, argv);

	ocre_container_release(*session->held);

	/* A script would take a part of a list for all of it */

	if (!rc && *session->output_error) {
		ocre_shell_message(session, "Failed to write the output: %s\n", strerror(*session->output_error));
		rc = -1;
	}

	return rc < 0 ? OCRE_SHELL_FAILED : rc;
}

/* The place of the command in the arguments. It is argc if there is none. A second "-v" is not valid, and it is here so
 * that nobody executes what comes after it.
 */
static int find_command(int argc, char *const *argv)
{
	return argc > 1 && !strcmp(argv[1], "-v") ? 2 : 1;
}

const char *ocre_shell_get_command(int argc, char *const *argv)
{
	const int i = find_command(argc, argv);

	return i < argc ? argv[i] : NULL;
}

int ocre_shell_get_failure(int argc, char *const *argv)
{
	int i = find_command(argc, argv);

	/* The name of the group can also be before it */

	i += i < argc && !strcmp(argv[i], "container");

	return i < argc && (!strcmp(argv[i], "run") || !strcmp(argv[i], "start")) ? OCRE_SHELL_NOT_STARTED
										  : OCRE_SHELL_FAILED;
}

int ocre_shell(struct ocre_context *ctx, const struct ocre_shell_io *io, int argc, char *argv[])
{
	struct ocre_container *held = NULL;
	int output_error = 0;
	const struct ocre_shell_session arguments = {
		.context = ctx, .io = io, .name = argv[0], .held = &held, .output_error = &output_error};
	const struct ocre_shell_session *session = &arguments;

	/* The commands use getopt() for their own options. This does not, because on Zephyr it is not possible to begin
	 * again at another place.
	 */

	int first = 1;
	bool verbose = false;

	for (; first < argc && argv[first][0] == '-'; first++) {
		if (strcmp(argv[first], "-v")) {
			ocre_shell_message(session, "Invalid option: '%s'\n", argv[first]);
			return OCRE_SHELL_FAILED;
		}

		if (verbose) {
			ocre_shell_message(session, "'-v' can be set only once\n\n");
			print_usage(session);
			return OCRE_SHELL_FAILED;
		}

		verbose = true;
	}

	if (argc <= first) {
		print_usage(session);
		return OCRE_SHELL_FAILED;
	}

	if (verbose && io->set_verbose) {
		io->set_verbose();
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[first], commands[i].name)) {
			return run(session, commands[i].func, argc - first, &argv[first]);
		}
	}

	for (size_t i = 0; i < sizeof(shortcuts) / sizeof(shortcuts[0]); i++) {
		if (!strcmp(argv[first], shortcuts[i].name)) {
			/* As if the user had typed the name of the group before it, which the group does not read */

			argv[first] = (char *)shortcuts[i].command;

			return run(session, shortcuts[i].group, argc - first + 1, &argv[first - 1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s %s'\n\n", argv[0], argv[first]);
	print_usage(session);

	return OCRE_SHELL_FAILED;
}
