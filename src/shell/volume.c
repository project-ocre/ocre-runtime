/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ocre/ocre.h>

#include "../ocre/util/volumes.h"

#include "command.h"
#include "volume.h"

/* Get the path of a volume, or of the directory with all of them if name is NULL. It should be freed by the caller. */
static char *get_path(const struct ocre_shell_session *session, const char *name)
{
	const char *working_directory = ocre_context_get_working_directory(session->context);
	if (!working_directory) {
		ocre_shell_message(session, "Failed to get the working directory\n");
		return NULL;
	}

	size_t size = strlen(working_directory) + strlen("/" OCRE_VOLUMES_DIR "/") + (name ? strlen(name) : 0) + 1;

	char *path = malloc(size);
	if (!path) {
		ocre_shell_message(session, "Failed to allocate memory for volume path\n");
		return NULL;
	}

	snprintf(path, size, "%s/" OCRE_VOLUMES_DIR "%s%s", working_directory, name ? "/" : "", name ? name : "");

	return path;
}

static bool is_directory(const char *path)
{
	struct stat st;

	return !stat(path, &st) && S_ISDIR(st.st_mode);
}

/* cppcheck-suppress constParameterPointer */
static int cmd_volume_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = 0;
	const struct dirent *entry;

	if (argc != 1) {
		ocre_shell_message(session, "'%s volume ls' does not take arguments\n\n", session->name);
		ocre_shell_message(session, "Usage: %s volume ls\n", session->name);
		ocre_shell_message(session, "\nLists the volumes.\n");
		return -1;
	}

	char *path = get_path(session, NULL);
	if (!path) {
		return -1;
	}

	/* It is only created with the first volume */

	DIR *d = opendir(path);
	if (!d && errno != ENOENT) {
		ocre_shell_message(session, "Failed to open directory '%s'\n", path);
		free(path);
		return -1;
	}

	free(path);

	ocre_shell_print(session, "NAME\n");

	while (d && (entry = readdir(d))) {
		if (!ocre_is_valid_name(entry->d_name)) {
			continue;
		}

		path = get_path(session, entry->d_name);
		if (!path) {
			ret = -1;
			break;
		}

		if (is_directory(path)) {
			ocre_shell_print(session, "%s\n", entry->d_name);
		}

		free(path);
	}

	if (d) {
		closedir(d);
	}

	return ret;
}

/* cppcheck-suppress constParameterPointer */
static int cmd_volume_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = -1;

	if (argc != 2) {
		ocre_shell_message(session, "'%s volume rm' requires exactly one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s volume rm VOLUME\n", session->name);
		ocre_shell_message(session, "\nRemoves a volume and all the files in it.\n");
		return -1;
	}

	if (!ocre_is_valid_name(argv[1])) {
		ocre_shell_message(
			session,
			"Invalid characters in volume name '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
			"cannot start with '.'\n",
			argv[1]);
		return -1;
	}

	char *path = get_path(session, argv[1]);
	if (!path) {
		return -1;
	}

	if (!is_directory(path)) {
		ocre_shell_message(session, "Volume '%s' does not exist\n", argv[1]);
	} else {
		int rc = ocre_context_remove_volume(session->context, argv[1]);
		if (rc > 0) {
			ocre_shell_message(session, "Volume '%s' is used by a container. Remove the container first.\n",
					   argv[1]);
		} else if (rc) {
			ocre_shell_message(session, "Failed to remove volume '%s'\n", argv[1]);
		} else {
			ret = 0;
		}
	}

	free(path);

	return ret;
}

static int print_usage(const struct ocre_shell_session *session, int argc, char **argv)
{
	ocre_shell_message(session, "Usage: %s volume <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  ls        List volumes\n");
	ocre_shell_message(session, "  rm        Remove a volume\n");
	return -1;
}

static const struct ocre_command commands[] = {
	{"help", print_usage},
	{"ls", cmd_volume_ls},
	{"rm", cmd_volume_rm},
};

int ocre_shell_cmd_volume(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session, argc, argv);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s volume %s'\n\n", session->name, argv[1]);

	return print_usage(session, argc, argv);
}
