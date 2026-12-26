/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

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

static void print_for_program(void *arg, const struct ocre_image *image)
{
	ocre_shell_print(arg, "%s\t%ju\t%s\n", image->name, (uintmax_t)image->size, image->sha256);
}

static int cmd_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	bool porcelain = ocre_shell_take_porcelain(&argc, &argv);

	if (argc > 2) {
		ocre_shell_message(session, "'%s image ls' requires at most one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s image ls [--porcelain] [IMAGE]\n", session->name);
		ocre_shell_message(session, "\nList images in local storage.\n");
		ocre_shell_message(session, "With '--porcelain', the output is for a program.\n");
		return -1;
	}

	const char *name = argc == 2 ? argv[1] : NULL;

	if (name && !ocre_shell_check_name(session, "image ID", name)) {
		return -1;
	}

	struct listing listing = {.session = session};

	if (ocre_context_get_images(session->context, name, porcelain ? print_for_program : print_image,
				    porcelain ? (void *)session : &listing)) {
		if (name) {
			ocre_shell_message(session, "Failed to stat image '%s'\n", name);
		} else {
			ocre_shell_message(session, "Failed to list images\n");
		}

		return -1;
	}

	if (!porcelain) {
		print_header(&listing);
	}

	return 0;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static void print_digest(void *arg, const struct ocre_image *image)
{
	ocre_shell_message(arg, "Digest: %s\n", image->sha256);
}

static int cmd_pull(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2 || argc > 3) {
		ocre_shell_message(session, "'%s image pull' requires one or two arguments\n\n", session->name);
		ocre_shell_message(session, "Usage: %s image pull URL [NAME]\n", session->name);
		ocre_shell_message(session, "\nDownloads an image from a remote repository to the local storage.\n");
		ocre_shell_message(session, "Without a name, it is the last part of the URL.\n");
		return -1;
	}

	const char *slash = strrchr(argv[1], '/');
	const char *local_name = argc == 3 ? argv[2] : slash ? slash + 1 : "";

	if (*local_name == '\0') {
		ocre_shell_message(session, "Cannot determine image name from URL '%s'\n", argv[1]);
		return -1;
	}

	if (!ocre_shell_check_name(session, "image ID", local_name)) {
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

static int cmd_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc != 2) {
		ocre_shell_message(session, "'%s image rm' requires exactly one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s image rm <IMAGE>\n", session->name);
		ocre_shell_message(session, "\nRemoves an image from local storage.\n");
		return -1;
	}

	if (!ocre_shell_check_name(session, "image ID", argv[1])) {
		return -1;
	}

	int rc = ocre_context_remove_image(session->context, argv[1]);
	if (rc > 0) {
		ocre_shell_message(session, "Image '%s' is used by a container. Remove the container first.\n",
				   argv[1]);
	} else if (rc) {
		ocre_shell_message(session, "Failed to remove image '%s'\n", argv[1]);
	}

	return rc ? -1 : 0;
}

static int print_usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  ls        List images\n");
	ocre_shell_message(session, "  pull      Pull an image\n");
	ocre_shell_message(session, "  rm        Remove an image\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},
	{"ls", cmd_ls},
	{"pull", cmd_pull},
	{"rm", cmd_rm},
};

int ocre_shell_cmd_image(const struct ocre_shell_session *session, int argc, char **argv)
{
	if (argc < 2) {
		return print_usage(session);
	}

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (!strcmp(argv[1], commands[i].name)) {
			return commands[i].func(session, argc - 1, &argv[1]);
		}
	}

	ocre_shell_message(session, "Invalid command: '%s image %s'\n\n", session->name, argv[1]);

	return print_usage(session);
}
