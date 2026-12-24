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
};

static const struct option long_options[] = {
	{"rm", no_argument, NULL, OPTION_RM},
	{"restart", required_argument, NULL, OPTION_RESTART},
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
	ocre_shell_message(session, "  -v VOLUME:MOUNTPOINT     Adds a volume to be mounted into the container\n");
	ocre_shell_message(session, "  -v /ABSPATH:MOUNTPOINT   Adds a directory to be mounted into the container\n");
	ocre_shell_message(session, "  -k CAPABILITY            Adds a capability to the container\n");
	ocre_shell_message(session, "  -e VAR=VALUE             Sets an environment variable in the container\n");
	ocre_shell_message(session, "  --rm                     Removes the container when it exits\n");
	ocre_shell_message(session,
			   "  --restart POLICY         Starts the container again when it exits: no (default),\n");
	ocre_shell_message(session, "                           on-failure[:MAX_RETRIES], always or unless-stopped\n");
	ocre_shell_message(session, "\nOptions '-v' and '-e' and '-k' can be supplied multiple times.\n");

	return -1;
}

int ocre_shell_cmd_container_create_run(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = -1;

	if (argc < 2) {
		ocre_shell_message(session, "'%s container %s' requires arguments\n\n", session->name, argv[0]);
		return usage(session, argv[0]);
	}

	bool detached = false;
	bool interactive = false;
	bool auto_remove = false;
	const char *restart = NULL;
	const char *runtime = NULL;
	const char *container_id = NULL;
	const char **capabilities = NULL;
	const char **environment = NULL;
	const char **mounts = NULL;

	size_t capabilities_count = 0;
	size_t environment_count = 0;
	size_t mounts_count = 0;

	int opt;
	while ((opt = getopt_long(argc, argv, "+de:ik:n:r:v:", long_options, NULL)) != -1) {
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
			case 'n': {
				if (container_id) {
					ocre_shell_message(session, "Container ID can be set only once\n\n");
					usage(session, argv[0]);
					goto cleanup;
				}

				/* Check if the provided container ID is valid */

				if (optarg && !ocre_is_valid_name(optarg)) {
					ocre_shell_message(
						session,
						"Invalid characters in container ID '%s'. Valid are [a-z0-9_-.] "
						"(lowercase alphanumeric) and cannot start with '.'\n",
						optarg);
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

				/* Check mounts parameters of format <source>:<destination>
				 * Destination should be absolute path
				 * We do not like anything to be mounted at '/'
				 * We handle '/' with the 'filesystem' capability.
				 */

				if (optarg[0] != '/') {
					ocre_shell_message(session,
							   "Invalid mount format: '%s': source must be absolute path\n",
							   optarg);
					goto cleanup;
				}

				char *dst = strchr(optarg, ':');
				if (!dst) {
					ocre_shell_message(
						session, "Invalid mount format: '%s': must be <source>:<destination>\n",
						optarg);
					goto cleanup;
				}

				dst++;

				if (dst[0] != '/') {
					ocre_shell_message(
						session,
						"Invalid mount format: '%s': destination must be absolute path\n",
						optarg);
					goto cleanup;
				}

				if (dst[1] == '\0') {
					ocre_shell_message(session,
							   "Invalid mount format: '%s': destination must not be '/'\n",
							   optarg);
					goto cleanup;
				}

				const char **new_mounts = realloc(mounts, sizeof(char *) * (mounts_count + 1));
				if (!new_mounts) {
					goto cleanup;
				}

				mounts = new_mounts;

				mounts[mounts_count++] = optarg;
				continue;
			}
			case 'k': {
				const char **new_capabilities =
					realloc(capabilities, sizeof(char *) * (capabilities_count + 1));
				if (!new_capabilities) {
					goto cleanup;
				}

				capabilities = new_capabilities;

				capabilities[capabilities_count++] = optarg;
				continue;
			}
			case 'e': {
				const char **new_environment =
					realloc(environment, sizeof(char *) * (environment_count + 1));
				if (!new_environment) {
					goto cleanup;
				}

				environment = new_environment;

				environment[environment_count++] = optarg;
				continue;
			}
			default: {
				/* There is no character for the long options */

				if (optopt > 0 && optopt < OPTION_RM) {
					ocre_shell_message(session, "Invalid option '-%c'\n", optopt);
				} else {
					ocre_shell_message(session, "Invalid option '%s'\n", argv[optind - 1]);
				}
				goto cleanup;
			}
		}
	}

	const char **terminated_environment = realloc(environment, sizeof(char *) * (environment_count + 1));
	if (!terminated_environment) {
		goto cleanup;
	}

	environment = terminated_environment;
	environment[environment_count++] = NULL;

	const char **terminated_capabilities = realloc(capabilities, sizeof(char *) * (capabilities_count + 1));
	if (!terminated_capabilities) {
		goto cleanup;
	}

	capabilities = terminated_capabilities;
	capabilities[capabilities_count++] = NULL;

	const char **terminated_mounts = realloc(mounts, sizeof(char *) * (mounts_count + 1));
	if (!terminated_mounts) {
		goto cleanup;
	}

	mounts = terminated_mounts;
	mounts[mounts_count++] = NULL;

	if (optind >= argc) {
		ocre_shell_message(session, "'%s container %s' requires at least one non option argument\n\n",
				   session->name, argv[0]);
		usage(session, argv[0]);
		goto cleanup;
	}

	/* Check if the provided image ID is valid */

	if (argv[optind] && !ocre_is_valid_name(argv[optind])) {
		ocre_shell_message(
			session,
			"Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
			"cannot start with '.'",
			argv[optind]);
		goto cleanup;
	}

	const struct ocre_container_args arguments = {
		.argv = (const char **)&argv[optind + 1],
		.capabilities = capabilities,
		.envp = environment,
		.mounts = mounts,
		.restart = restart,
		.interactive = interactive,
	};

	struct ocre_container *container = ocre_context_create_container(
		session->context, argv[optind], runtime, container_id, detached, auto_remove, &arguments, -1, -1, -1);

	if (!container) {
		ocre_shell_message(session, "Failed to create container\n");
		goto cleanup;
	}

	if (!strcmp(argv[0], "run")) {
		ocre_container_set_foreground(container, session->io->out, session->io->err);

		if (ocre_container_start(container)) {
			ocre_shell_message(session, "Failed to start container\n");
			goto cleanup;
		}
	}

	if (detached || !strcmp(argv[0], "create")) {
		const char *cid = ocre_container_get_id(container);

		ocre_shell_print(session, "%s\n", cid);
	}

	ret = 0;

cleanup:
	free(mounts);
	free(capabilities);
	free(environment);

	return ret;
}
