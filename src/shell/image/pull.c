/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image pull URL\n", session->name); // TODO: NAME[:TAG|@DIGEST]
	ocre_shell_message(session, "\nDownloads an image from a remote repository to the local storage.\n");
	return -1;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static void print_digest(void *arg, const struct ocre_image *image)
{
	ocre_shell_message(arg, "Digest: %s\n", image->sha256);
}

int ocre_shell_cmd_image_pull(const struct ocre_shell_session *session, int argc, char **argv)
{
	const char *local_name = NULL;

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

	ocre_shell_message(session, "Pulling '%s' from '%s'\n", local_name, argv[1]);

	int rc = ocre_context_pull_image(session->context, argv[1], local_name, session->io->err);
	if (rc > 0) {
		ocre_shell_message(session, "Image '%s' already exists\n", local_name);
		return -1;
	}

	if (rc) {
		ocre_shell_message(session, "Failed to download image '%s'\n", argv[1]);
		return -1;
	}

	/* Somebody else could have removed it in the meantime, but the download was successful */

	ocre_context_get_images(session->context, local_name, print_digest, (void *)session);

	ocre_shell_print(session, "%s\n", local_name);

	return 0;
}
