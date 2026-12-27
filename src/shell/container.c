/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

/* For the commands that take one container and nothing else. Returns NULL, after telling the user why, if the arguments
 * are wrong or if there is no such container.
 */
static struct ocre_container *get_only_argument(const struct ocre_shell_session *session, int argc, char **argv,
						const char *description)
{
	if (argc != 2) {
		ocre_shell_message(session, "'%s container %s' requires exactly one argument\n\n", session->name,
				   argv[0]);
		ocre_shell_message(session, "Usage: %s container %s CONTAINER\n", session->name, argv[0]);
		ocre_shell_message(session, "\n%s\n", description);
		return NULL;
	}

	return ocre_shell_find_container(session, argv[1]);
}

static int cmd_start(const struct ocre_shell_session *session, int argc, char **argv)
{
	int exit_status;

	struct ocre_container *container =
		get_only_argument(session, argc, argv, "Starts a container in the Ocre context.");
	if (!container) {
		return OCRE_SHELL_NOT_STARTED;
	}

	ocre_container_status_t status = ocre_container_get_status(container);
	if (status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_EXITED &&
	    status != OCRE_CONTAINER_STATUS_STOPPED) {
		ocre_shell_message(session, "Container '%s' is not ready to run\n", argv[1]);
		return OCRE_SHELL_NOT_STARTED;
	}

	/* If it removes itself, nobody can ask this after it has ended */

	const bool detached = ocre_container_is_detached(container);

	ocre_container_set_foreground(container, session->io->out, session->io->err);

	const int rc = ocre_container_start_and_wait(container, &exit_status, session->io->cancel);
	if (rc > 0) {
		/* As on Linux. If it does not end, the user can also cancel this. */

		ocre_container_kill(container);
		ocre_container_wait(container, NULL, session->io->cancel);
		return OCRE_SHELL_CANCELLED;
	}

	if (rc) {
		ocre_shell_message(session, "Failed to start container '%s'\n", argv[1]);
		return OCRE_SHELL_NOT_STARTED;
	}

	if (detached) {
		ocre_shell_print(session, "%s\n", argv[1]);
	}

	return ocre_shell_exit_code(exit_status);
}

static int cmd_pause(const struct ocre_shell_session *session, int argc, char **argv)
{
	struct ocre_container *container =
		get_only_argument(session, argc, argv, "Pauses a container in the Ocre context.");
	if (!container) {
		return -1;
	}

	if (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
		ocre_shell_message(session, "Container '%s' is not running\n", argv[1]);
		return -1;
	}

	if (ocre_container_pause(container)) {
		ocre_shell_message(session, "Failed to pause container '%s'\n", argv[1]);
		return -1;
	}

	ocre_shell_print(session, "%s\n", argv[1]);

	return 0;
}

static int cmd_unpause(const struct ocre_shell_session *session, int argc, char **argv)
{
	struct ocre_container *container =
		get_only_argument(session, argc, argv, "Unpauses a container in the Ocre context.");
	if (!container) {
		return -1;
	}

	if (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_PAUSED) {
		ocre_shell_message(session, "Container '%s' is not paused\n", argv[1]);
		return -1;
	}

	if (ocre_container_unpause(container)) {
		ocre_shell_message(session, "Failed to unpause container '%s'\n", argv[1]);
		return -1;
	}

	ocre_shell_print(session, "%s\n", argv[1]);

	return 0;
}

static int cmd_wait(const struct ocre_shell_session *session, int argc, char **argv)
{
	int exit_status;

	struct ocre_container *container = get_only_argument(session, argc, argv, "Waits for a container to exit.");
	if (!container) {
		return -1;
	}

	ocre_container_status_t status = ocre_container_get_status(container);
	if (status == OCRE_CONTAINER_STATUS_UNKNOWN || status == OCRE_CONTAINER_STATUS_CREATED) {
		ocre_shell_message(session, "Container '%s' has not started\n", argv[1]);
		return -1;
	}

	const int rc = ocre_container_wait(container, &exit_status, session->io->cancel);
	if (rc > 0) {
		return OCRE_SHELL_CANCELLED;
	}

	if (rc) {
		ocre_shell_message(session, "Failed to wait for container '%s'\n", argv[1]);
		return -1;
	}

	ocre_shell_print(session, "%d\n", ocre_shell_exit_code(exit_status));

	return 0;
}

static int cmd_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	struct ocre_container *container =
		get_only_argument(session, argc, argv, "Removes a stopped container from the Ocre context.");
	if (!container) {
		return -1;
	}

	ocre_container_status_t status = ocre_container_get_status(container);
	if (status != OCRE_CONTAINER_STATUS_EXITED && status != OCRE_CONTAINER_STATUS_STOPPED &&
	    status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_ERROR) {
		ocre_shell_message(session, "Container '%s' is in use\n", argv[1]);
		return -1;
	}

	if (ocre_context_remove_container(session->context, container)) {
		ocre_shell_message(session, "Failed to remove container '%s'\n", argv[1]);
		return -1;
	}

	ocre_shell_print(session, "%s\n", argv[1]);

	return 0;
}

static int print_usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  run       Created and starts a new container\n");
	ocre_shell_message(session, "  create    Create a new container\n");
	ocre_shell_message(session, "  start     Start a container\n");
	ocre_shell_message(session, "  stop      Stop a running or paused container\n");
	ocre_shell_message(session, "  kill      Kill a running or paused container\n");
	ocre_shell_message(session, "  pause     Pause a running container\n");
	ocre_shell_message(session, "  unpause   Resume a paused container\n");
	ocre_shell_message(session, "  wait      Wait for a container to exit\n");
	ocre_shell_message(session, "  attach    Connect to a container that is running\n");
	ocre_shell_message(session, "  logs      Show the output of a container\n");
	ocre_shell_message(session, "  ps        List containers\n");
	ocre_shell_message(session, "  rm        Remove a stopped container\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},					 //
	{"run", ocre_shell_cmd_container_create_run},	 //
	{"create", ocre_shell_cmd_container_create_run}, //
	{"start", cmd_start},				 //
	{"stop", ocre_shell_cmd_container_stop},	 //
	{"attach", ocre_shell_cmd_container_attach},	 //
	{"kill", ocre_shell_cmd_container_kill},	 //
	{"pause", cmd_pause},				 //
	{"unpause", cmd_unpause},			 //
	{"wait", cmd_wait},				 //
	{"logs", ocre_shell_cmd_container_logs},	 //
	{"ps", ocre_shell_cmd_container_ps},		 //
	{"rm", cmd_rm},					 //
};

int ocre_shell_cmd_container(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s container %s'\n\n", session->name, argv[1]);

	return print_usage(session);
}
