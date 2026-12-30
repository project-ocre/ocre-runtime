/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <getopt.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../command.h"

/* Options without a short form. These cannot be valid characters. */
enum {
	OPTION_RM = 256,
	OPTION_RESTART,
	OPTION_NO_NEED,
	OPTION_PULL,
	OPTION_ENTRYPOINT,
};

static const struct option long_options[] = {
	{"rm", no_argument, NULL, OPTION_RM},
	{"restart", required_argument, NULL, OPTION_RESTART},
	{"no-need", required_argument, NULL, OPTION_NO_NEED},
	{"pull", required_argument, NULL, OPTION_PULL},
	{"entrypoint", required_argument, NULL, OPTION_ENTRYPOINT},
	{NULL, 0, NULL, 0},
};

static int usage(const struct ocre_shell_session *session, const char *cmd)
{
	ocre_shell_message(session, "Usage: %s container %s [options] IMAGE [ARG...]\n", session->name, cmd);
	if (!strcmp(cmd, "create")) {
		ocre_shell_message(session, "\nCreates a container in the Ocre context.\n");
	} else if (!strcmp(cmd, "run")) {
		ocre_shell_message(session, "\nCreates and starts a container in the Ocre context.\n");
	}
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -d                       Creates a detached container\n");
	ocre_shell_message(session,
			   "  -i                       Keeps the input of a detached container open, for 'attach'\n");
	ocre_shell_message(session, "  -n CONTAINER_ID          Specifies a container ID\n");
	ocre_shell_message(session, "  -r RUNTIME               Specifies the runtime engine to use\n");
	ocre_shell_message(session, "  --entrypoint PROGRAM     Runs another program of the image\n");
	ocre_shell_message(session, "  -v VOLUME:MOUNTPOINT[:ro]\n");
	ocre_shell_message(session, "                           Adds a volume to be mounted into the container\n");
	ocre_shell_message(session, "  -v /ABSPATH:MOUNTPOINT[:ro]\n");
	ocre_shell_message(session,
			   "                           Adds a directory or a file to be mounted into the container\n");
	ocre_shell_message(session, "  -D PATH=DRIVER[,OPTION[=VALUE]]...\n");
	ocre_shell_message(session,
			   "                           Adds a virtual file, served by a driver, to the container\n");
	ocre_shell_message(session, "  -k CAPABILITY            Adds a capability to the container\n");
	ocre_shell_message(session, "  -e VAR[=VALUE]           Sets an environment variable in the container\n");
	ocre_shell_message(session, "  --rm                     Removes the container when it exits\n");
	ocre_shell_message(session,
			   "  --restart POLICY         Starts the container again when it exits: no (default),\n");
	ocre_shell_message(session, "                           on-failure[:MAX_RETRIES], always or unless-stopped.\n");
	ocre_shell_message(session, "                           Needs '-d', and cannot be used with '--rm'\n");
	ocre_shell_message(session, "  --no-need NAME           Ignores something that the image needs, or 'all'\n");
	ocre_shell_message(session,
			   "  --pull POLICY            Downloads the image: missing (default), always or never\n");
	ocre_shell_message(session,
			   "\nOptions '-v', '-D', '-e', '-k' and '--no-need' can be supplied multiple times.\n");

	return -1;
}

/* A variable with the value that it has for this command */
struct value {
	struct value *next;
	char text[];
};

/* The user can give only the name of a variable. If this command does not have it, the container does not get it
 * either, and only the name stays. Returns negative if there is not enough memory.
 */
static int add_own_value(const char **variable, struct value **values)
{
	const char *own = strchr(*variable, '=') ? NULL : getenv(*variable);

	if (!own) {
		return 0;
	}

	const size_t len = strlen(*variable);
	struct value *value = malloc(sizeof(*value) + len + strlen(own) + sizeof("="));

	if (!value) {
		return -1;
	}

	memcpy(value->text, *variable, len);
	value->text[len] = '=';
	strcpy(value->text + len + 1, own);
	value->next = *values;
	*values = value;
	*variable = value->text;

	return 0;
}

int ocre_shell_cmd_container_create_run(const struct ocre_shell_session *session, int argc, char **argv)
{
	/* The user must be able to tell the exit code of a container from a failure of this command */

	const bool run = !strcmp(argv[0], "run");
	int ret = run ? OCRE_SHELL_NOT_STARTED : -1;

	if (argc < 2) {
		ocre_shell_message(session, "'%s container %s' requires arguments\n\n", session->name, argv[0]);
		usage(session, argv[0]);
		return ret;
	}

	bool detached = false;
	bool interactive = false;
	bool auto_remove = false;
	const char *restart = NULL;
	const char *policy = "missing";
	const char *runtime = NULL;
	const char *entrypoint = NULL;
	const char *container_id = NULL;

	/* None of the lists can have more entries than there are arguments, and each one ends with NULL */

	const size_t size = argc + 1;
	const char **lists = calloc(5 * size, sizeof(char *));
	if (!lists) {
		ocre_shell_message(session, "Not enough memory for the options\n");
		return ret;
	}

	const char **capabilities = lists;
	const char **environment = lists + size;
	const char **mounts = lists + 2 * size;
	const char **devices = lists + 3 * size;
	const char **no_needs = lists + 4 * size;

	size_t capabilities_count = 0;
	size_t environment_count = 0;
	struct value *values = NULL;
	size_t mounts_count = 0;
	size_t devices_count = 0;
	size_t no_needs_count = 0;

	int opt;
	while ((opt = getopt_long(argc, argv, "+:dD:e:ik:n:r:v:", long_options, NULL)) != -1) {
		switch (opt) {
			case 'd': {
				if (detached) {
					ocre_shell_message(session, "Detached mode can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				detached = true;
				continue;
			}
			case 'i': {
				if (interactive) {
					ocre_shell_message(session, "The open input can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				interactive = true;
				continue;
			}
			case OPTION_RM: {
				if (auto_remove) {
					ocre_shell_message(session, "Automatic removal can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				auto_remove = true;
				continue;
			}
			case OPTION_RESTART: {
				if (restart) {
					ocre_shell_message(session, "Restart policy can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				restart = optarg;
				continue;
			}
			case OPTION_PULL: {
				if (strcmp(optarg, "missing") && strcmp(optarg, "always") && strcmp(optarg, "never")) {
					ocre_shell_message(session, "Invalid value of '--pull': '%s'\n\n", optarg);
					usage(session, argv[0]);
					goto cleanup;
				}

				policy = optarg;
				continue;
			}
			case OPTION_ENTRYPOINT: {
				if (entrypoint) {
					ocre_shell_message(session, "The entrypoint can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				entrypoint = optarg;
				continue;
			}
			case OPTION_NO_NEED: {
				no_needs[no_needs_count++] = optarg;
				continue;
			}
			case 'n': {
				if (container_id) {
					ocre_shell_message(session, "Container ID can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				if (!ocre_shell_check_name(session, "container ID", optarg)) {
					goto cleanup;
				}

				container_id = optarg;
				continue;
			}
			case 'r': {
				if (runtime) {
					ocre_shell_message(session, "Runtime engine can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				runtime = optarg;
				continue;
			}
			case 'v': {
				const char *error = ocre_check_mount(optarg);
				if (error) {
					ocre_shell_message(session, "Invalid mount format: '%s': %s\n", optarg, error);
					goto cleanup;
				}

				mounts[mounts_count++] = optarg;
				continue;
			}
			case 'D': {
				const char *error = ocre_check_device(optarg);
				if (error) {
					ocre_shell_message(session, "Invalid device format: '%s': %s\n", optarg, error);
					goto cleanup;
				}

				devices[devices_count++] = optarg;
				continue;
			}
			case 'k': {
				capabilities[capabilities_count++] = optarg;
				continue;
			}
			case 'e': {
				environment[environment_count] = optarg;

				if (add_own_value(&environment[environment_count++], &values)) {
					ocre_shell_message(session, "Not enough memory for the options\n");
					goto cleanup;
				}

				continue;
			}
			default: {
				/* There is no character for the long options */

				const char short_form[] = {'-', (char)optopt, '\0'};
				const char *name = optopt > 0 && optopt < OPTION_RM ? short_form : argv[optind - 1];

				ocre_shell_message(session,
						   opt == ':' ? "Option '%s' needs a value\n" : "Invalid option '%s'\n",
						   name);
				goto cleanup;
			}
		}
	}

	if (optind >= argc) {
		ocre_shell_message(session, "'%s container %s' requires at least one non option argument\n\n",
				   session->name, argv[0]);
		usage(session, argv[0]);
		goto cleanup;
	}

	if (ocre_shell_pull_for_container(session, policy, argv[optind])) {
		goto cleanup;
	}

	const struct ocre_container_args arguments = {
		.runtime = runtime,
		.entrypoint = entrypoint,
		.argv = (const char **)&argv[optind + 1],
		.capabilities = capabilities,
		.envp = environment,
		.mounts = mounts,
		.devices = devices,
		.restart = restart,
		.auto_remove = auto_remove,
		.interactive = interactive,
		.no_needs = no_needs,
		.warning = ocre_shell_print_warning,
		.warning_arg = (void *)session,
	};

	struct ocre_error error;
	struct ocre_container *container = ocre_context_create_container(session->context, argv[optind], container_id,
									 detached, &arguments, &error);

	if (!container || ocre_context_hold_container(session->context, container)) {
		/* Without an error, somebody else was faster */

		ocre_error_set(&error, OCRE_ERROR_NOT_FOUND, "The new container was removed");
		ocre_shell_fail(session, "create container", &error);
		goto cleanup;
	}

	*session->held = container;

	int exit_status = 0;

	if (run) {
		ocre_shell_use_terminal(session, container);

		const int rc = ocre_container_start_and_wait(container, &exit_status, session->io->cancel, &error);
		if (rc > 0) {
			/* As on Linux. If it does not end, the user can also cancel this. */

			ocre_container_kill(container, NULL);
			ocre_container_wait(container, NULL, session->io->cancel, NULL);
			ret = OCRE_SHELL_CANCELLED;
			goto cleanup;
		}

		if (rc) {
			ocre_shell_fail(session, "start container", &error);
			goto cleanup;
		}
	}

	if (detached || !run) {
		ocre_shell_print(session, "%s\n", ocre_container_get_id(container));
	}

	ret = ocre_shell_exit_code(exit_status);

cleanup:
	while (values) {
		struct value *next = values->next;

		free(values);
		values = next;
	}

	free(lists);

	return ret;
}
