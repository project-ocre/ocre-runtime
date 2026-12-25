/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image ls [IMAGE]\n", session->name);
	ocre_shell_message(session, "\nList images in local storage.\n");
	return -1;
}

struct listing {
	const struct ocre_shell_session *session;
	bool has_header;
};

/* If the first image cannot be listed, there is only the message about it */
static void print_header(struct listing *listing)
{
	if (!listing->has_header) {
		ocre_shell_print(listing->session, "SHA-256\t\t\t\t\t\t\t\t\tSIZE\tNAME\n");
		listing->has_header = true;
	}
}

static void print_image(void *arg, const struct ocre_image *image)
{
	struct listing *listing = arg;

	print_header(listing);
	ocre_shell_print(listing->session, "%s\t%ju\t%s\n", image->sha256, (uintmax_t)image->size, image->name);
}

int ocre_shell_cmd_image_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc > 2) {
		ocre_shell_message(session, "'%s image ls' requires at most one argument\n\n", session->name);
		return usage(session);
	}

	const char *name = argc == 2 ? argv[1] : NULL;

	/* Check if the provided image ID is valid */

	if (name && !ocre_is_valid_name(name)) {
		ocre_shell_message(session,
				   "Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase "
				   "alphanumeric) and cannot start with '.'\n",
				   name);
		return -1;
	}

	struct listing listing = {.session = session};

	if (ocre_context_get_images(session->context, name, print_image, &listing)) {
		if (name) {
			ocre_shell_message(session, "Failed to stat image '%s'\n", name);
		} else {
			ocre_shell_message(session, "Failed to list images\n");
		}

		return -1;
	}

	print_header(&listing);

	return 0;
}
