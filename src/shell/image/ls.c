/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <dirent.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>

#include <ocre/ocre.h>

#include "../command.h"
#include "sha256_file.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image ls [IMAGE]\n", session->name);
	ocre_shell_message(session, "\nList images in local storage.\n");
	return -1;
}

static void header(const struct ocre_shell_session *session)
{
	ocre_shell_print(session, "SHA-256\t\t\t\t\t\t\t\t\tSIZE\tNAME\n");
}

static int list_image(const struct ocre_shell_session *session, const char *name, const char *path)
{
	struct stat st;

	if (!path) {
		ocre_shell_message(session, "Invalid image path\n");
		return -1;
	}

	if (stat(path, &st)) {
		ocre_shell_message(session, "Failed to stat image '%s'\n", path);
		return -1;
	}

	if (S_ISREG(st.st_mode)) {
		char hash[65] = {0}; /* hash[64] is null-byte */

		ocre_shell_sha256_file(path, hash);

		ocre_shell_print(session, "%s\t%ju\t%s\n", hash, (uintmax_t)st.st_size, name);
	}

	return 0;
}

static int list_images(const struct ocre_shell_session *session, const char *path)
{
	int ret = 0;
	DIR *d;
	const struct dirent *dir;

	d = opendir(path);
	if (!d) {
		ocre_shell_message(session, "Failed to open directory '%s'\n", path);
		return -1;
	}

	while ((dir = readdir(d)) != NULL) {
		/* For example, a download that has not finished */

		if (!ocre_is_valid_name(dir->d_name)) {
			continue;
		}

		char *image_path = malloc(strlen(path) + strlen(dir->d_name) + 2);
		if (!image_path) {
			ocre_shell_message(session, "Failed to allocate memory for image path\n");
			ret = -1;
			break;
		}

		strcpy(image_path, path);
		strcat(image_path, "/");
		strcat(image_path, dir->d_name);

		if (list_image(session, dir->d_name, image_path)) {
			ocre_shell_message(session, "Failed to list image '%s'\n", image_path);
			ret = -1;
		}

		free(image_path);
	}

	closedir(d);

	return ret;
}

/* cppcheck-suppress constParameterPointer */
int ocre_shell_cmd_image_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = 0;

	switch (argc) {
		case 1: {
			const char *working_directory = ocre_context_get_working_directory(session->context);
			if (!working_directory) {
				ocre_shell_message(session, "Failed to get the working directory\n");
				return -1;
			}

			char *image_dir = malloc(strlen(working_directory) + strlen("/images") + 1);
			if (!image_dir) {
				ocre_shell_message(session, "Failed to allocate memory for image directory path\n");
				return -1;
			}

			strcpy(image_dir, working_directory);
			strcat(image_dir, "/images");

			header(session);

			if (list_images(session, image_dir)) {
				ocre_shell_message(session, "Failed to list images in directory '%s'\n", image_dir);
				ret = -1;
			}

			free(image_dir);

			break;
		}
		case 2: {
			const char *working_directory = ocre_context_get_working_directory(session->context);
			if (!working_directory) {
				ocre_shell_message(session, "Failed to get the working directory\n");
				return -1;
			}

			/* Check if the provided image ID is valid */

			if (argv[1] && !ocre_is_valid_name(argv[1])) {
				ocre_shell_message(
					session,
					"Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase "
					"alphanumeric) and cannot start with '.'\n",
					argv[1]);
				return -1;
			}

			char *image_path = malloc(strlen(working_directory) + strlen("/images") + strlen(argv[1]) + 2);
			if (!image_path) {
				ocre_shell_message(session, "Failed to allocate memory for image path\n");
				return -1;
			}

			strcpy(image_path, working_directory);
			strcat(image_path, "/images/");
			strcat(image_path, argv[1]);

			header(session);

			if (list_image(session, argv[1], image_path)) {
				ocre_shell_message(session, "Failed to list image '%s'\n", image_path);
				ret = -1;
			}

			free(image_path);

			break;
		}
		default: {
			ocre_shell_message(session, "'%s image ls' requires at most one argument\n\n", session->name);
			return usage(session);
		}
	}

	return ret;
}
