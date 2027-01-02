/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* 'ocre image load' and 'ocre image save'. The files belong to the user, so the command opens them. */

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "command.h"

#ifndef O_CLOEXEC
/* On Zephyr, no other program can get the files */
#define O_CLOEXEC 0
#endif

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static void print_loaded(void *arg, const char *name, const char *digest)
{
	(void)digest;

	ocre_shell_print(arg, "Loaded %s\n", name);
}

static int usage_load(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image load [-t NAME] [--platform PLATFORM] [FILE|URL]\n", session->name);
	ocre_shell_message(session, "\nLoads images from a file with the image layout of OCI, or from the standard "
				    "input.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -i FILE                  The same as FILE\n");
	ocre_shell_message(session, "  -t NAME                  The name for the image, instead of the one in the "
				    "file\n");
	ocre_shell_message(session, "  --platform PLATFORM      Stores the program for another platform\n");

	return -1;
}

/* Also with something else than http. Then the download tells what is possible. */
static bool is_url(const char *file)
{
	return strstr(file, "://");
}

int ocre_shell_cmd_image_load(const struct ocre_shell_session *session, int argc, char **argv)
{
	static const struct option long_options[] = {{"platform", required_argument, NULL, 'p'}, {NULL, 0, NULL, 0}};
	int opt;
	const char *file = NULL;
	const char *name = NULL;
	struct ocre_image_options options = {
		.loaded = print_loaded, .warning = ocre_shell_print_warning, .arg = (void *)session};
	struct ocre_error error;

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:i:t:", long_options)) != -1) {
		if (opt == 'i') {
			file = given.value;
		} else if (opt == 't') {
			name = given.value;
		} else if (opt == 'p') {
			options.platform = given.value;
		} else {
			ocre_shell_invalid_option(session, &given, opt, argv, long_options);
			return usage_load(session);
		}
	}

	if (argc - given.index > (file ? 0 : 1)) {
		ocre_shell_message(session, "'%s image load' loads one file\n\n", session->name);
		return usage_load(session);
	}

	file = given.index < argc ? argv[given.index] : file;

	if (file && is_url(file)) {
		return ocre_context_download_image(session->context, file, name, session->io->err, &options, &error)
			       ? ocre_shell_fail(session, "load image", &error)
			       : 0;
	}

	if (!file && (session->io->in < 0 || session->io->terminal)) {
		ocre_shell_message(session, "'%s image load' needs a file or a URL here\n\n", session->name);
		return usage_load(session);
	}

	const int fd = file ? open(file, O_RDONLY | O_CLOEXEC) : session->io->in;

	if (fd < 0) {
		ocre_shell_message(session, "Failed to open '%s': %s\n", file, strerror(errno));
		return -1;
	}

	const int rc = ocre_context_load_image(session->context, fd, name, &options, &error);

	if (file) {
		close(fd);
	}

	return rc ? ocre_shell_fail(session, "load image", &error) : 0;
}

static int usage_save(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image save [-o FILE] IMAGE...\n", session->name);
	ocre_shell_message(session, "\nSaves images to one file with the image layout of OCI.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -o FILE                  The file, instead of the standard output\n");

	return -1;
}

/* A file only gets its name when it is complete. So if something fails, the old one is still there. Something else than
 * a file, such as a pipe or a terminal, is only written.
 */
static int save_to_file(const struct ocre_shell_session *session, const char *const *names, const char *file)
{
	struct stat st;
	int fd;
	struct ocre_error error = {0};
	const bool direct = !stat(file, &st) && !S_ISREG(st.st_mode);
	const size_t size = strlen(file) + sizeof(".partial-99");
	char *path = malloc(size);

	if (!path) {
		ocre_shell_message(session, "Failed to save image: Not enough memory\n");
		return -1;
	}

	if (direct) {
		snprintf(path, size, "%s", file);
		fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
	} else {
		/* Somebody else can save to the same file now, or something is left from an earlier try. A random name
		 * would not work on a device without random numbers. Zephyr ignores O_EXCL and opens what is left, so
		 * empty it.
		 */

		for (int i = 0; i < 100; i++) {
			snprintf(path, size, "%s.partial-%d", file, i);
			fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC, 0666);
			if (fd >= 0 || errno != EEXIST) {
				break;
			}
		}
	}

	if (fd < 0) {
		ocre_shell_message(session, "Failed to create '%s': %s\n", path, strerror(errno));
		free(path);
		return -1;
	}

	int rc = ocre_context_save_image(session->context, names, fd, &error);

	/* This writes what is still in the buffers, so it can fail too */

	if ((close(fd) || (!rc && !direct && rename(path, file))) && !rc) {
		ocre_error_set(&error, OCRE_ERROR_FAILED, "Failed to write '%s': %s", file, strerror(errno));
		rc = -1;
	}

	if (rc && !direct) {
		unlink(path);
	}

	free(path);

	return rc ? ocre_shell_fail(session, "save image", &error) : 0;
}

int ocre_shell_cmd_image_save(const struct ocre_shell_session *session, int argc, char **argv)
{
	int opt;
	const char *file = NULL;
	struct ocre_error error;

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:o:", NULL)) != -1) {
		if (opt != 'o') {
			ocre_shell_invalid_option(session, &given, opt, argv, NULL);
			return usage_save(session);
		}

		file = given.value;
	}

	if (given.index >= argc) {
		ocre_shell_message(session, "'%s image save' requires at least one image\n\n", session->name);
		return usage_save(session);
	}

	/* The arguments of a program end with NULL */

	const char *const *names = (const char *const *)&argv[given.index];

	if (file) {
		return save_to_file(session, names, file);
	}

	if (session->io->prints) {
		ocre_shell_message(session, "'%s image save' does not write to a terminal. Use '-o FILE'\n\n",
				   session->name);
		return usage_save(session);
	}

	return ocre_context_save_image(session->context, names, session->io->out, &error)
		       ? ocre_shell_fail(session, "save image", &error)
		       : 0;
}
