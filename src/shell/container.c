/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

#include "container/create.h"
#include "container/kill.h"
#include "container/logs.h"
#include "container/pause.h"
#include "container/ps.h"
#include "container/rm.h"
#include "container/start.h"
#include "container/stop.h"
#include "container/unpause.h"
#include "container/wait.h"

static int print_usage(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	fprintf(stderr, "Usage: %s container <COMMAND>\n", argv0);

	fprintf(stderr, "\nCommands:\n");
	fprintf(stderr, "  run       Created and starts a new container\n");
	fprintf(stderr, "  create    Create a new container\n");
	fprintf(stderr, "  start     Start a container\n");
	// fprintf(stderr, "  stop      Stop a running or paused container\n");
	fprintf(stderr, "  kill      Kill a running or paused container\n");
	// fprintf(stderr, "  pause     Pause a running container\n");
	// fprintf(stderr, "  unpause   Resume a paused container\n");
	fprintf(stderr, "  wait      Wait for a container to exit\n");
	fprintf(stderr, "  logs      Show the output of a container\n");
	fprintf(stderr, "  ps        List containers\n");
	fprintf(stderr, "  rm        Remove a stopped container\n");
	return 0;
}

static const struct ocre_command commands[] = {
	{"help", print_usage},				 //
	{"run", ocre_shell_cmd_container_create_run},	 //
	{"create", ocre_shell_cmd_container_create_run}, //
	{"start", ocre_shell_cmd_container_start},	 //
	{"stop", ocre_shell_cmd_container_stop},	 //
	{"kill", ocre_shell_cmd_container_kill},	 //
	{"pause", ocre_shell_cmd_container_pause},	 //
	{"unpause", ocre_shell_cmd_container_unpause},	 //
	{"wait", ocre_shell_cmd_container_wait},	 //
	{"logs", ocre_shell_cmd_container_logs},	 //
	{"ps", ocre_shell_cmd_container_ps},		 //
	{"rm", ocre_shell_cmd_container_rm},		 //
};

int ocre_shell_cmd_container(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(ctx, argv0, argc, argv);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(ctx, argv0, argc - 1, &argv[1]);
		}
	}

	fprintf(stderr, "Invalid command: '%s container %s'\n\n", argv0, argv[1]);

	print_usage(ctx, argv0, argc, argv);

	return -1;
}
