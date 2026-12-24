/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <ocre/ocre.h>
#include <ocre/platform/download.h>

#include "../command.h"
#include "sha256_file.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image pull URL\n", session->name); // TODO: NAME[:TAG|@DIGEST]
	ocre_shell_message(session, "\nDownloads an image from a remote repository to the local storage.\n");
	return -1;
}

/* cppcheck-suppress constParameterPointer */
int ocre_shell_cmd_image_pull(const struct ocre_shell_session *session, int argc, char **argv)
{
	char *local_name = NULL;
	int ret = -1;

	if (argc < 2) {
		ocre_shell_message(session, "'%s image pull' requires at least one argument\n\n", session->name);
		return usage(session);
	}

	if (argc == 2) {
		local_name = strrchr(argv[1], '/');
		if (local_name == NULL) {
			ocre_shell_message(session, "'Cannot determine image name from URL '%s'\n", argv[1]);
			return -1;
		} else {
			local_name++;
		}
		if (*local_name == '\0') {
			ocre_shell_message(session, "'Cannot determine image name from URL '%s'\n", argv[1]);
			return -1;
		}

	} else {
		local_name = argv[2];
	}

	/* Check if the provided image ID is valid */

	if (!ocre_is_valid_name(local_name)) {
		ocre_shell_message(session,
				   "Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase "
				   "alphanumeric) and cannot start with '.'\n",
				   local_name);
		return -1;
	}

	const char *working_directory = ocre_context_get_working_directory(session->context);
	if (!working_directory) {
		ocre_shell_message(session, "Failed to get the working directory\n");
		return -1;
	}

	char *image_path = malloc(strlen(working_directory) + strlen("/images/") + strlen(local_name) + 1);
	if (!image_path) {
		ocre_shell_message(session, "Failed to allocate memory for image directory path\n");
		return -1;
	}

	strcpy(image_path, working_directory);
	strcat(image_path, "/images/");
	strcat(image_path, local_name);

	/* Check if image already exists */

	struct stat st;

	ret = stat(image_path, &st);
	if (!ret) {
		ocre_shell_message(session, "Image '%s' already exists\n", local_name);
		ret = -1;
		goto finish;
	}

	ocre_shell_message(session, "Pulling '%s' from '%s'\n", local_name, argv[1]);

	ret = ocre_platform_download_file(argv[1], image_path, session->io->err);
	if (ret) {
		ocre_shell_message(session, "Failed to download image '%s'\n", argv[1]);
		goto finish;
	}

	char hash[65] = {0}; /* hash[64] is null-byte */

	ocre_shell_sha256_file(image_path, hash);

	ocre_shell_message(session, "Digest: %s\n", hash);

	ocre_shell_print(session, "%s\n", local_name);

finish:
	free(image_path);

	return ret;
}
