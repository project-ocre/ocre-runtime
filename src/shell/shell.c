/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _POSIX_C_SOURCE 200809L

#include <string.h>
#include <unistd.h>
#include <stdbool.h>

#include <ocre/ocre.h>

#include "command.h"
#include "image.h"
#include "image/ls.h"
#include "image/pull.h"
#include "volume.h"
#include "container.h"
#include "container/attach.h"
#include "container/kill.h"
#include "container/logs.h"
#include "container/pause.h"
#include "container/ps.h"
#include "container/rm.h"
#include "container/start.h"
#include "container/unpause.h"
#include "container/stop.h"
#include "container/wait.h"
#include "container/create.h"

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

static int print_usage(const struct ocre_shell_session *session, int argc, char **argv)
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
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session, argc, argv);

	return 0;
}

static const struct ocre_command commands[] = {
	/* general commands */
	{"help", help},
	{"version", print_version},
	{"image", ocre_shell_cmd_image},
	{"volume", ocre_shell_cmd_volume},
	{"container", ocre_shell_cmd_container},
	/* container shortcuts */
	{"logs", ocre_shell_cmd_container_logs},
	{"ps", ocre_shell_cmd_container_ps},
	{"create", ocre_shell_cmd_container_create_run},
	{"run", ocre_shell_cmd_container_create_run},
	{"start", ocre_shell_cmd_container_start},
	{"stop", ocre_shell_cmd_container_stop},
	{"attach", ocre_shell_cmd_container_attach},
	{"kill", ocre_shell_cmd_container_kill},
	{"wait", ocre_shell_cmd_container_wait},
	{"pause", ocre_shell_cmd_container_pause},
	{"unpause", ocre_shell_cmd_container_unpause},
	{"rm", ocre_shell_cmd_container_rm},
	/* image shortcuts */
	{"images", ocre_shell_cmd_image_ls},
	{"pull", ocre_shell_cmd_image_pull},
};

struct ocre_container *ocre_shell_get_container(const struct ocre_shell_session *session, const char *id)
{
	ocre_container_release(*session->held);
	*session->held = NULL;

	struct ocre_container *container = ocre_context_get_container_by_id(session->context, id);
	if (!container || ocre_context_hold_container(session->context, container)) {
		return NULL;
	}

	*session->held = container;

	/* In the meantime, it could have been replaced by another one with the same address */

	return strcmp(ocre_container_get_id(container), id) ? NULL : container;
}

int ocre_shell(struct ocre_context *ctx, const struct ocre_shell_io *io, int argc, char *argv[])
{
	struct ocre_container *held = NULL;
	const struct ocre_shell_session arguments = {.context = ctx, .io = io, .name = argv[0], .held = &held};
	const struct ocre_shell_session *session = &arguments;

	/* The commands use getopt() for their own options. This does not, because on Zephyr it is not possible to begin
	 * again at another place.
	 */

	int first = 1;
	bool verbose = false;

	for (; first < argc && argv[first][0] == '-'; first++) {
		if (strcmp(argv[first], "-v")) {
			ocre_shell_message(session, "Invalid option: '%s'\n", argv[first]);
			return -1;
		}

		if (verbose) {
			ocre_shell_message(session, "'-v' can be set only once\n\n");
			print_usage(session, argc, argv);
			return -1;
		}

		verbose = true;
	}

	if (argc <= first) {
		return print_usage(session, argc, argv);
	}

	if (verbose) {
		ocre_shell_message(session, "Using context: %p\n", ctx);

		if (io->set_verbose) {
			io->set_verbose();
		}
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[first], commands[i].name)) {
			/* Forget the previous command, if there was one in this program. With 1, some libraries
			 * would continue in the middle of its options.
			 */

			optind = 0;

			int rc = commands[i].func(session, argc - first, &argv[first]);

			ocre_container_release(held);

			return rc;
		}
	}

	ocre_shell_message(session, "Invalid command: '%s %s'\n\n", argv[0], argv[first]);

	return print_usage(session, argc, argv);
}
