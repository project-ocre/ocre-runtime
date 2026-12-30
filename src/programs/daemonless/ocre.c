/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/process_name.h>
#include <ocre/shell/shell.h>

#include "../../ocre/oci/keys.h"
#include "../common/local.h"
#include "../common/supervisor.h"
#include "../daemon/client/connection.h"
#include "../daemon/ocred/server.h"
#include "user_directory.h"

/** Environment variable with the working directory */
#define WORKDIR_ENV "OCRE_WORKDIR"

#ifdef OCRE_USER_DIRECTORY
#define DEFAULT_DIRECTORY "~/.local/share/ocre"
#else
#define DEFAULT_DIRECTORY CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY
#endif

#define KILL_RETRY_MS	    50
#define SHUTDOWN_TIMEOUT_MS (OCRE_SUPERVISOR_STOP_TIMEOUT_MS + 5000)
#define KILL_TIMEOUT_MS	    2000

/* The commands for the service of the system. The shell does not know about them, because they are not for a daemon. */

static int boot(struct local *local)
{
	return ocre_local_boot(local);
}

static int shut_down(struct local *local)
{
	int failures = 0;

	for (int i = 0; i < SHUTDOWN_TIMEOUT_MS / KILL_RETRY_MS && failures < OCRE_SHUTDOWN_FAILURES; i++) {
		const int running = ocre_local_shut_down(local, false);

		if (!running) {
			return 0;
		}

		failures += running < 0;
		usleep(KILL_RETRY_MS * 1000);
	}

	/* The kernel ends the containers together with their supervisors */

	for (int i = 0; i < KILL_TIMEOUT_MS / KILL_RETRY_MS; i++) {
		if (!ocre_local_shut_down(local, true)) {
			return 0;
		}

		usleep(KILL_RETRY_MS * 1000);
	}

	fprintf(stderr, "There can be containers that are still running\n");

	return -1;
}

static const struct {
	const char *name;
	int (*func)(struct local *local);
} service_commands[] = {
	{"boot", boot},
	{"shutdown", shut_down},
};

static int run_service_command(int (*func)(struct local *local), const char *workdir)
{
	/* The messages go to the user, so only use them for errors */

	__ocre_log_level = 1;

	if (ocred_server_reserve_stdio()) {
		return 1;
	}

	struct ocre_error error = {0};
	struct local *local = ocre_local_open(workdir, true, &error);
	if (!local) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	int rc = func(local);

	ocre_local_close(local);

	return rc ? 1 : 0;
}

/* What is only in this program. The rest is told by the shell. */
static void print_help(void)
{
	fprintf(stderr, "\nWithout a daemon:\n");
	fprintf(stderr, "  -w WORKDIR  Use this working directory (default: %s).\n", DEFAULT_DIRECTORY);
	fprintf(stderr, "              It must be the first option. " WORKDIR_ENV " does the same\n");
	fprintf(stderr, "  --only-signed-images\n");
	fprintf(stderr, "              Refuse the images that no trusted key has signed. It must be before -v\n");
	fprintf(stderr, "  boot        Start the containers with a restart policy, after the system has started\n");
	fprintf(stderr, "  shutdown    Stop all the containers. 'boot' can start them again\n");
}

int main(int argc, char *argv[])
{
	const char *workdir = NULL;

	argv = ocre_platform_keep_arguments(argc, argv);

	/* Whoever has started us can ignore it, and then we could not wait for our processes */

	signal(SIGCHLD, SIG_DFL);

	/* The shell does not know about these options, because it uses an existing context */

	if (argc > 1 && !strcmp(argv[1], "-w")) {
		if (argc < 3 || argv[2][0] == '\0') {
			fprintf(stderr, "Usage: %s [-w WORKDIR] [--only-signed-images] [-v] <COMMAND>\n", argv[0]);
			return 1;
		}

		workdir = argv[2];

		argv[2] = argv[0];
		argv += 2;
		argc -= 2;
	}

	if (argc > 1 && !strcmp(argv[1], "--only-signed-images")) {
		ocre_oci_keys_require(true);

		argv[1] = argv[0];
		argv++;
		argc--;
	}

	const struct ocre_shell_io io = {.in = STDIN_FILENO,
					 .cancel = -1,
					 .prints = isatty(STDOUT_FILENO),
					 .terminal = isatty(STDIN_FILENO),
					 .out = STDOUT_FILENO,
					 .err = STDERR_FILENO,
					 .mode = "daemonless",
					 .set_verbose = ocre_connection_set_verbose};

	const char *command = ocre_shell_get_command(argc, argv);

	/* These do not need a working directory, so it does not matter if there is something wrong with it */

	if (!command || !strcmp(command, "help") || !strcmp(command, "version")) {
		const int rc = ocre_shell(NULL, &io, argc, argv);

		if (!command || strcmp(command, "version")) {
			print_help();
		}

		return rc;
	}

	if (!workdir) {
		workdir = getenv(WORKDIR_ENV);
		workdir = workdir && workdir[0] != '\0' ? workdir : NULL;
	}

#ifdef OCRE_USER_DIRECTORY
	if (!workdir && !(workdir = ocre_user_directory_create())) {
		return ocre_shell_get_failure(argc, argv);
	}
#endif

	for (size_t i = 0; i < sizeof(service_commands) / sizeof(service_commands[0]); i++) {
		if (strcmp(command, service_commands[i].name)) {
			continue;
		}

		if (argv[argc - 1] != command) {
			fprintf(stderr, "'%s %s' does not take arguments\n", argv[0], command);
			return 1;
		}

		return run_service_command(service_commands[i].func, workdir);
	}

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize Ocre\n");
		return ocre_shell_get_failure(argc, argv);
	}

	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(workdir, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return ocre_shell_get_failure(argc, argv);
	}

	const int rc = ocre_shell(context, &io, argc, argv);

	/* The containers are still in the working directory, and the detached ones are still running */

	ocre_destroy_context(context);
	ocre_deinitialize();

	return rc;
}
