/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

#include "container/create.h"
#include "container/attach.h"
#include "container/kill.h"
#include "container/logs.h"
#include "container/pause.h"
#include "container/ps.h"
#include "container/rm.h"
#include "container/start.h"
#include "container/stop.h"
#include "container/unpause.h"
#include "container/wait.h"

static int print_usage(const struct ocre_shell_session *session, int argc, char **argv)
{
	ocre_shell_message(session, "Usage: %s container <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  run       Created and starts a new container\n");
	ocre_shell_message(session, "  create    Create a new container\n");
	ocre_shell_message(session, "  start     Start a container\n");
	// ocre_shell_message(session, "  stop      Stop a running or paused container\n");
	ocre_shell_message(session, "  kill      Kill a running or paused container\n");
	// ocre_shell_message(session, "  pause     Pause a running container\n");
	// ocre_shell_message(session, "  unpause   Resume a paused container\n");
	ocre_shell_message(session, "  wait      Wait for a container to exit\n");
	ocre_shell_message(session, "  attach    Connect to a container that is running\n");
	ocre_shell_message(session, "  logs      Show the output of a container\n");
	ocre_shell_message(session, "  ps        List containers\n");
	ocre_shell_message(session, "  rm        Remove a stopped container\n");
	return 0;
}

static const struct ocre_command commands[] = {
	{"help", print_usage},				 //
	{"run", ocre_shell_cmd_container_create_run},	 //
	{"create", ocre_shell_cmd_container_create_run}, //
	{"start", ocre_shell_cmd_container_start},	 //
	{"stop", ocre_shell_cmd_container_stop},	 //
	{"attach", ocre_shell_cmd_container_attach},	 //
	{"kill", ocre_shell_cmd_container_kill},	 //
	{"pause", ocre_shell_cmd_container_pause},	 //
	{"unpause", ocre_shell_cmd_container_unpause},	 //
	{"wait", ocre_shell_cmd_container_wait},	 //
	{"logs", ocre_shell_cmd_container_logs},	 //
	{"ps", ocre_shell_cmd_container_ps},		 //
	{"rm", ocre_shell_cmd_container_rm},		 //
};

int ocre_shell_cmd_container(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session, argc, argv);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s container %s'\n\n", session->name, argv[1]);

	print_usage(session, argc, argv);

	return -1;
}
