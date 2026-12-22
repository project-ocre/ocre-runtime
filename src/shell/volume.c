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

#include "../ocre/util/rm_rf.h"

#include "command.h"
#include "volume.h"

/* Get the path of a volume, or of the directory with all of them if name is NULL. It should be freed by the caller. */
static char *get_path(const struct ocre_context *ctx, const char *name)
{
	const char *working_directory = ocre_context_get_working_directory(ctx);
	if (!working_directory) {
		fprintf(stderr, "Failed to get the working directory\n");
		return NULL;
	}

	size_t size = strlen(working_directory) + strlen("/volumes/") + (name ? strlen(name) : 0) + 1;

	char *path = malloc(size);
	if (!path) {
		fprintf(stderr, "Failed to allocate memory for volume path\n");
		return NULL;
	}

	snprintf(path, size, "%s/volumes%s%s", working_directory, name ? "/" : "", name ? name : "");

	return path;
}

static bool is_directory(const char *path)
{
	struct stat st;

	return !stat(path, &st) && S_ISDIR(st.st_mode);
}

/* cppcheck-suppress constParameterPointer */
static int cmd_volume_ls(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	int ret = 0;
	const struct dirent *entry;

	if (argc != 1) {
		fprintf(stderr, "'%s volume ls' does not take arguments\n\n", argv0);
		fprintf(stderr, "Usage: %s volume ls\n", argv0);
		fprintf(stderr, "\nLists the volumes.\n");
		return -1;
	}

	char *path = get_path(ctx, NULL);
	if (!path) {
		return -1;
	}

	/* It is only created with the first volume */

	DIR *d = opendir(path);
	if (!d && errno != ENOENT) {
		fprintf(stderr, "Failed to open directory '%s'\n", path);
		free(path);
		return -1;
	}

	free(path);

	printf("NAME\n");

	while (d && (entry = readdir(d))) {
		if (!ocre_is_valid_name(entry->d_name)) {
			continue;
		}

		path = get_path(ctx, entry->d_name);
		if (!path) {
			ret = -1;
			break;
		}

		if (is_directory(path)) {
			printf("%s\n", entry->d_name);
		}

		free(path);
	}

	if (d) {
		closedir(d);
	}

	return ret;
}

/* cppcheck-suppress constParameterPointer */
static int cmd_volume_rm(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	int ret = -1;

	if (argc != 2) {
		fprintf(stderr, "'%s volume rm' requires exactly one argument\n\n", argv0);
		fprintf(stderr, "Usage: %s volume rm VOLUME\n", argv0);
		fprintf(stderr, "\nRemoves a volume and all the files in it.\n");
		return -1;
	}

	if (!ocre_is_valid_name(argv[1])) {
		fprintf(stderr,
			"Invalid characters in volume name '%s'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
			"cannot start with '.'\n",
			argv[1]);
		return -1;
	}

	char *path = get_path(ctx, argv[1]);
	if (!path) {
		return -1;
	}

	/* Danger: we do not check if the volume is in use */

	if (!is_directory(path)) {
		fprintf(stderr, "Volume '%s' does not exist\n", argv[1]);
	} else if (rm_rf(path)) {
		fprintf(stderr, "Failed to remove volume '%s'\n", argv[1]);
	} else {
		ret = 0;
	}

	free(path);

	return ret;
}

static int print_usage(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	fprintf(stderr, "Usage: %s volume <COMMAND>\n", argv0);

	fprintf(stderr, "\nCommands:\n");
	fprintf(stderr, "  ls        List volumes\n");
	fprintf(stderr, "  rm        Remove a volume\n");
	return -1;
}

static const struct ocre_command commands[] = {
	{"help", print_usage},
	{"ls", cmd_volume_ls},
	{"rm", cmd_volume_rm},
};

int cmd_volume(struct ocre_context *ctx, const char *argv0, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(ctx, argv0, argc, argv);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(ctx, argv0, argc - 1, &argv[1]);
		}
	}

	fprintf(stderr, "Invalid command: '%s volume %s'\n\n", argv0, argv[1]);

	return print_usage(ctx, argv0, argc, argv);
}
