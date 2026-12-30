/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <getopt.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/ocre.h>

#include "command.h"

/* How many digits of a digest the user sees. They are enough for the commands. */
#define SHORT_DIGEST_SIZE (strlen("sha256:") + 12)

#define SIZE_TEXT_SIZE	  24

/* In a table, everything is text */
struct row {
	char *name;
	char *digest;
	char *platform;
	char *created;
	char size[SIZE_TEXT_SIZE];
};

struct listing {
	const struct ocre_shell_session *session;
	bool only_names;
	bool full_digests;
	bool failed;	 /* There was not enough memory */
	char *old_files; /* NULL if there are none */
	size_t count;
	struct row *rows;
};

static void format_size(uint64_t size, char text[SIZE_TEXT_SIZE])
{
	static const char *const units[] = {"B", "KB", "MB", "GB"};
	size_t unit = 0;
	uint64_t tenths = size * 10;

	while (tenths >= 10240 && unit < sizeof(units) / sizeof(units[0]) - 1) {
		tenths = (tenths + 512) / 1024;
		unit++;
	}

	if (unit < 2) {
		snprintf(text, SIZE_TEXT_SIZE, "%" PRIu64 " %s", (tenths + 5) / 10, units[unit]);
	} else {
		snprintf(text, SIZE_TEXT_SIZE, "%" PRIu64 ".%" PRIu64 " %s", tenths / 10, tenths % 10, units[unit]);
	}
}

/* Print a text that comes from an image. It must not change anything in the terminal, or look like another line. */
static void print_text(const struct ocre_shell_session *session, const char *text)
{
	while (*text) {
		const size_t len =
			strcspn(text, "\\\x7f\x01\x02\x03\x04\x05\x06\x07\x08\t\n\x0b\x0c\r\x0e\x0f\x10\x11\x12"
				      "\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f");

		ocre_shell_print(session, "%.*s", (int)len, text);
		text += len;

		if (*text == '\n') {
			ocre_shell_print(session, "\\n");
		} else if (*text == '\\') {
			ocre_shell_print(session, "\\\\");
		} else if (*text) {
			ocre_shell_print(session, "\\x%02x", (unsigned char)*text);
		}

		text += *text ? 1 : 0;
	}
}

/* Before version 0.9.0, an image was a file with any name */
static void add_old_file(struct listing *listing, const char *name)
{
	const size_t len = listing->old_files ? strlen(listing->old_files) : 0;
	const size_t size = len + strlen(name) + 2;
	char *larger = realloc(listing->old_files, size);

	if (larger) {
		listing->old_files = larger;
		snprintf(larger + len, size - len, " %s", name);
	}

	listing->failed = listing->failed || !larger;
}

static void add_row(void *arg, const struct ocre_image *image)
{
	struct listing *listing = arg;
	const char *digest = image->digest;

	if (!digest) {
		add_old_file(listing, image->name);
		return;
	}

	struct row *larger = realloc(listing->rows, (listing->count + 1) * sizeof(*larger));

	if (!larger) {
		listing->failed = true;
		return;
	}

	/* The date is enough. The algorithm is always the same. */

	struct row *row = &larger[listing->count++];
	const char *created = image->created ? image->created : "-";
	const int digest_size = (int)(listing->full_digests ? strlen(digest) : SHORT_DIGEST_SIZE);
	const char *shown = !listing->full_digests && !strncmp(digest, "sha256:", 7) ? digest + 7 : digest;

	listing->rows = larger;
	row->name = strdup(image->name ? image->name : "<none>");
	row->digest = listing->only_names ? strdup(digest) : strndup(shown, digest_size - (shown - digest));
	row->platform = strdup(image->platform ? image->platform : "-");
	row->created = strndup(created, strcspn(created, "T"));
	format_size(image->size, row->size);

	listing->failed = listing->failed || !row->name || !row->digest || !row->platform || !row->created;
}

static void widen(int *width, const char *text)
{
	const int len = (int)strlen(text);

	*width = len > *width ? len : *width;
}

static void print_table(const struct listing *listing)
{
	static const struct row header = {
		.name = "NAME", .digest = "DIGEST", .platform = "PLATFORM", .created = "CREATED", .size = "SIZE"};
	int name = 0, digest = 0, platform = 0, size = 0;

	for (size_t i = 0; i <= listing->count; i++) {
		const struct row *row = i ? &listing->rows[i - 1] : &header;

		widen(&name, row->name);
		widen(&digest, row->digest);
		widen(&platform, row->platform);
		widen(&size, row->size);
	}

	for (size_t i = 0; i <= listing->count; i++) {
		const struct row *row = i ? &listing->rows[i - 1] : &header;

		ocre_shell_print(listing->session, "%-*s  %-*s  %-*s  %-*s  %s\n", name, row->name, digest, row->digest,
				 platform, row->platform, size, row->size, row->created);
	}
}

static void print_names(const struct listing *listing)
{
	for (size_t i = 0; i < listing->count; i++) {
		const struct row *row = &listing->rows[i];

		ocre_shell_print(listing->session, "%s\n", row->name[0] == '<' ? row->digest : row->name);
	}
}

static void free_rows(struct listing *listing)
{
	for (size_t i = 0; i < listing->count; i++) {
		free(listing->rows[i].name);
		free(listing->rows[i].digest);
		free(listing->rows[i].platform);
		free(listing->rows[i].created);
	}

	free(listing->rows);
}

static void print_for_program(void *arg, const struct ocre_image *image)
{
	/* Files of older versions are not images */

	if (image->digest) {
		ocre_shell_print(arg, "%s\t%ju\t%s\t%s\t%s\n", image->name ? image->name : "", (uintmax_t)image->size,
				 image->digest, image->platform ? image->platform : "",
				 image->created ? image->created : "");
	}
}

static int usage_ls(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image ls [-q] [--digests] [--porcelain] [IMAGE]\n", session->name);
	ocre_shell_message(session, "\nLists the images in the local storage.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -q                       Only prints the names\n");
	ocre_shell_message(session, "  --digests                Shows the complete digests\n");
	ocre_shell_message(session, "  --porcelain              The output is for a program\n");

	return -1;
}

static int list(const struct ocre_shell_session *session, const char *name, bool porcelain, struct listing *listing)
{
	struct ocre_error error;

	/* If some of them cannot be read, the user still sees the others */

	const int rc = ocre_context_get_images(session->context, name, porcelain ? print_for_program : add_row,
					       porcelain ? (void *)session : listing, &error);

	if (listing->failed) {
		ocre_shell_message(session, "Failed to list images: Not enough memory\n");
	} else if (listing->only_names) {
		print_names(listing);
	} else if (!porcelain && (!rc || listing->count)) {
		print_table(listing);
	}

	if (listing->old_files && !listing->only_names) {
		ocre_shell_print(session, "\nImages of older versions, which cannot be used anymore:%s\n",
				 listing->old_files);
		ocre_shell_print(session, "To remove one: ocre image rm NAME\n");
	}

	free_rows(listing);
	free(listing->old_files);

	if (rc) {
		return ocre_shell_fail(session, name ? "get image" : "list images", &error);
	}

	return listing->failed ? -1 : 0;
}

static int cmd_ls(const struct ocre_shell_session *session, int argc, char **argv)
{
	static const struct option long_options[] = {{"digests", no_argument, NULL, 'd'}, {NULL, 0, NULL, 0}};
	int opt;
	bool porcelain = ocre_shell_take_porcelain(&argc, &argv);
	struct listing listing = {.session = session};

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:q", long_options)) != -1) {
		if (opt == 'q') {
			listing.only_names = true;
		} else if (opt == 'd') {
			listing.full_digests = true;
		} else {
			ocre_shell_invalid_option(session, &given, opt, argv, long_options);
			return usage_ls(session);
		}
	}

	if (argc - given.index > 1 || (porcelain && (listing.only_names || listing.full_digests))) {
		ocre_shell_message(session, porcelain ? "'--porcelain' cannot be used with other options\n\n"
						      : "'image ls' requires at most one argument\n\n");
		return usage_ls(session);
	}

	return list(session, given.index < argc ? argv[given.index] : NULL, porcelain, &listing);
}

struct inspection {
	const struct ocre_shell_session *session;
	const char *field; /* NULL for all of them */
};

static void print_field(void *arg, const char *field, const char *value)
{
	const struct inspection *inspection = arg;

	if (!inspection->field) {
		print_text(inspection->session, field);
		ocre_shell_print(inspection->session, ": ");
	} else if (strcmp(inspection->field, field) != 0) {
		return;
	}

	print_text(inspection->session, value);
	ocre_shell_print(inspection->session, "\n");
}

static int cmd_inspect(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	bool valid = true;
	struct ocre_error error;
	struct inspection inspection = {.session = session};

	struct ocre_shell_options given = {.index = 1};

	while (valid && (opt = ocre_shell_next_option(&given, argc, argv, "+:f:", NULL)) != -1) {
		valid = opt == 'f';

		if (valid) {
			inspection.field = given.value;
		} else {
			ocre_shell_invalid_option(session, &given, opt, argv, NULL);
		}
	}

	if (!valid || argc - given.index != 1) {
		ocre_shell_message(session, "Usage: %s image inspect [-f FIELD] IMAGE\n", session->name);
		ocre_shell_message(session, "\nShows what an image says about itself. With '-f', only this field.\n");
		return -1;
	}

	return ocre_context_inspect_image(session->context, argv[given.index], print_field, &inspection, &error)
		       ? ocre_shell_fail(session, "inspect image", &error)
		       : 0;
}

static int cmd_tag(const struct ocre_shell_session *session, int argc, char **argv)
{
	struct ocre_error error;

	if (argc != 3) {
		ocre_shell_message(session, "Usage: %s image tag IMAGE NAME\n", session->name);
		ocre_shell_message(session, "\nGives another name to an image.\n");
		return -1;
	}

	return ocre_context_tag_image(session->context, argv[1], argv[2], &error)
		       ? ocre_shell_fail(session, "tag image", &error)
		       : 0;
}

static int cmd_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = 0;

	if (argc < 2) {
		ocre_shell_message(session, "'%s image rm' requires at least one argument\n\n", session->name);
		ocre_shell_message(session, "Usage: %s image rm IMAGE...\n", session->name);
		ocre_shell_message(session, "\nRemoves names of images. The last name also removes the image.\n");
		return -1;
	}

	/* One that is still used does not keep the others */

	for (int i = 1; i < argc; i++) {
		struct ocre_error error;

		if (ocre_context_remove_image(session->context, argv[i], &error)) {
			ret = ocre_shell_fail(session, "remove image", &error);
		}
	}

	return ret;
}

struct pruned {
	const struct ocre_shell_session *session;
	size_t count;
	uint64_t size;
};

static void print_pruned(void *arg, const struct ocre_image *image)
{
	struct pruned *pruned = arg;

	pruned->count++;
	pruned->size += image->size;

	if (image->name) {
		ocre_shell_print(pruned->session, "%s\n", image->name);
	} else {
		ocre_shell_print(pruned->session, "%.*s\n", (int)SHORT_DIGEST_SIZE, image->digest);
	}
}

static int cmd_prune(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	bool all = false;
	bool dry_run = false;
	bool valid = true;
	struct ocre_error error;
	struct pruned pruned = {.session = session};

	struct ocre_shell_options given = {.index = 1};

	while (valid && (opt = ocre_shell_next_option(&given, argc, argv, "+:an", NULL)) != -1) {
		all = all || opt == 'a';
		dry_run = dry_run || opt == 'n';
		valid = opt == 'a' || opt == 'n';

		if (!valid) {
			ocre_shell_invalid_option(session, &given, opt, argv, NULL);
		}
	}

	if (!valid || given.index < argc) {
		ocre_shell_message(session, "Usage: %s image prune [-a] [-n]\n", session->name);
		ocre_shell_message(session, "\nRemoves the images without a name that no container uses.\n");
		ocre_shell_message(session, "\nOptions:\n");
		ocre_shell_message(session, "  -a                       Also the ones that have a name\n");
		ocre_shell_message(session, "  -n                       Only shows what it would remove\n");
		return -1;
	}

	const int rc = ocre_context_prune_images(session->context, all, dry_run, print_pruned, &pruned, &error);

	/* What was removed before a failure is gone */

	if (!rc || pruned.count) {
		char size[SIZE_TEXT_SIZE];

		format_size(pruned.size, size);
		ocre_shell_print(session, "%zu image%s, %s\n", pruned.count, pruned.count == 1 ? "" : "s", size);
	}

	return rc ? ocre_shell_fail(session, "remove images", &error) : 0;
}

static int print_usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image <COMMAND>\n", session->name);

	ocre_shell_message(session, "\nCommands:\n");
	ocre_shell_message(session, "  inspect   Show what an image says about itself\n");
	ocre_shell_message(session, "  load      Load images from a file or a URL\n");
	ocre_shell_message(session, "  ls        List images\n");
	ocre_shell_message(session, "  prune     Remove images that nobody needs\n");
	ocre_shell_message(session, "  pull      Download an image from a registry\n");
	ocre_shell_message(session, "  rm        Remove images\n");
	ocre_shell_message(session, "  save      Save images to a file\n");
	ocre_shell_message(session, "  tag       Give another name to an image\n");
	return -1;
}

static int help(const struct ocre_shell_session *session, int argc, char **argv)
{
	print_usage(session);

	return 0;
}

static const struct ocre_command commands[] = {
	{"help", help},
	{"inspect", cmd_inspect},
	{"load", ocre_shell_cmd_image_load},
	{"ls", cmd_ls},
	{"prune", cmd_prune},
	{"pull", ocre_shell_cmd_image_pull},
	{"rm", cmd_rm},
	{"save", ocre_shell_cmd_image_save},
	{"tag", cmd_tag},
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
