/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What uses a registry: 'ocre image pull', the option '--pull', 'ocre login' and 'ocre logout' */

#include <getopt.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/terminal.h>

#include "command.h"

/* The tokens of some registries have more than 2000 characters */
#define MAX_PASSWORD_SIZE 4096

#define CTRL_C		  0x03
#define CTRL_D		  0x04
#define BACKSPACE	  0x08
#define DELETE		  0x7f

/* Pull */

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static void print_digest(void *arg, const char *name, const char *digest)
{
	(void)name;

	ocre_shell_print(arg, "%s\n", digest);
}

static int pull(const struct ocre_shell_session *session, const char *name, const struct ocre_image_options *options)
{
	struct ocre_error error;

	if (!ocre_context_pull_image(session->context, name, session->io->err, options, &error)) {
		return 0;
	}

	ocre_shell_message(session, "Failed to pull '%s': %s\n", name, error.text);
	ocre_error_clear(&error);

	return -1;
}

/* A name with a registry, as in ocre_oci_reference_parse() */
static bool is_full_name(const char *name)
{
	const size_t len = strcspn(name, "/");

	return name[len] && strcspn(name, ".:") < len;
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
	(void)arg;
	(void)image;
}

int ocre_shell_pull_for_container(const struct ocre_shell_session *session, const char *policy, const char *name)
{
	struct ocre_error error;
	const struct ocre_image_options options = {.warning = ocre_shell_print_warning, .arg = (void *)session};

	if (!is_full_name(name) || !strcmp(policy, "never")) {
		return 0;
	}

	if (!strcmp(policy, "missing")) {
		if (!ocre_context_get_images(session->context, name, ignore_image, NULL, &error)) {
			return 0;
		}

		if (error.code != OCRE_ERROR_NOT_FOUND) {
			return ocre_shell_fail(session, "get image", &error);
		}

		ocre_error_clear(&error);
	}

	return pull(session, name, &options);
}

static int usage_pull(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image pull [--plain-http] [--platform PLATFORM] NAME\n", session->name);
	ocre_shell_message(session, "\nDownloads an image from a registry, and prints its digest.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  --plain-http             Uses http and not https\n");
	ocre_shell_message(session, "  --platform PLATFORM      Downloads the program for another platform\n");

	return -1;
}

int ocre_shell_cmd_image_pull(const struct ocre_shell_session *session, int argc, char **argv)
{
	static const struct option long_options[] = {
		{"plain-http", no_argument, NULL, 'h'},
		{"platform", required_argument, NULL, 'p'},
		{NULL, 0, NULL, 0},
	};
	int opt;
	struct ocre_image_options options = {
		.loaded = print_digest, .warning = ocre_shell_print_warning, .arg = (void *)session};

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:", long_options)) != -1) {
		if (opt == 'h') {
			options.plain_http = true;
		} else if (opt == 'p') {
			options.platform = given.value;
		} else {
			ocre_shell_invalid_option(session, &given, opt, argv, long_options);
			return usage_pull(session);
		}
	}

	if (argc - given.index != 1) {
		ocre_shell_message(session, "'%s image pull' downloads one image\n\n", session->name);
		return usage_pull(session);
	}

	return pull(session, argv[given.index], &options);
}

/* Login */

/* Returns 1 at the end of the line, 0 if there is more, and -1 if the user does not want to go on */
static int take_key(char key, char *password, size_t *len)
{
	if (key == CTRL_C || key == CTRL_D) {
		return -1;
	}

	if (key == '\r' || key == '\n') {
		return 1;
	}

	if (key == BACKSPACE || key == DELETE) {
		*len -= *len ? 1 : 0;
	} else if (*len + 1 < MAX_PASSWORD_SIZE) {
		password[(*len)++] = key;
	} else {
		return -1;
	}

	return 0;
}

/* Get what the user types, without showing it */
static int ask_password(const struct ocre_shell_session *session, char *password)
{
	int ret = 0;
	size_t len = 0;
	struct ocre_platform_terminal terminal;

	ocre_shell_message(session, "Password: ");
	ocre_platform_terminal_open(&terminal, session->io->in);

	while (terminal.input >= 0 && !ret) {
		char key;

		ret = ocre_platform_terminal_read(&terminal, &key, 1) > 0 ? take_key(key, password, &len) : -1;
	}

	ocre_platform_terminal_close(&terminal);
	ocre_shell_message(session, "\n");
	password[len] = '\0';

	return ret > 0 ? 0 : -1;
}

/* Get the first line of the standard input. What comes after it is not needed, and maybe the input stays open. */
static int read_password(const struct ocre_shell_session *session, char *password)
{
	size_t len = 0;
	size_t end;
	ssize_t size;

	do {
		size = read(session->io->in, password + len, MAX_PASSWORD_SIZE - 1 - len);
		len += size > 0 ? (size_t)size : 0;
		password[len] = '\0';
		end = strcspn(password, "\r\n");
	} while (size > 0 && end == len);

	/* If there is no end of the line and the buffer is full, there can be more. A zero byte is not the end. */

	if (size < 0 || end == MAX_PASSWORD_SIZE - 1 || (end < len && !password[end])) {
		return -1;
	}

	password[end] = '\0';

	return 0;
}

static int usage_login(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s login -u USER [--password-stdin] REGISTRY\n", session->name);
	ocre_shell_message(session, "\nSaves the user and the password for a registry, such as ghcr.io.\n");
	ocre_shell_message(session, "\nOptions:\n");
	ocre_shell_message(session, "  -u USER                  The name of the user\n");
	ocre_shell_message(session, "  --password-stdin         Reads the password from the standard input\n");

	return -1;
}

static int log_in(const struct ocre_shell_session *session, const char *registry, const char *user, bool from_input)
{
	int ret = -1;
	struct ocre_error error;
	char *password = malloc(MAX_PASSWORD_SIZE);

	if (!password) {
		ocre_shell_message(session, "Not enough memory for the password\n");
	} else if (from_input ? read_password(session, password) : ask_password(session, password)) {
		ocre_shell_message(session, "Failed to read the password\n");
	} else if (!*password) {
		ocre_shell_message(session, "The password is empty\n");
	} else {
		ret = ocre_context_login(session->context, registry, user, password, &error)
			      ? ocre_shell_fail(session, "log in", &error)
			      : 0;
	}

	/* Do not leave it in the memory for whoever gets this block next. Without "volatile", the compiler removes
	 * this. */

	for (volatile char *c = password; password && c < password + MAX_PASSWORD_SIZE; c++) {
		*c = '\0';
	}

	free(password);

	return ret;
}

int ocre_shell_cmd_login(const struct ocre_shell_session *session, int argc, char **argv)
{
	static const struct option long_options[] = {{"password-stdin", no_argument, NULL, 'p'}, {NULL, 0, NULL, 0}};
	int opt;
	bool from_input = false;
	const char *user = NULL;
	const char *registry = NULL;

	/* People also write the registry first, as for the other programs. On some systems, getopt() cannot go on after
	 * it, so take it out.
	 */

	if (argc > 1 && argv[1][0] != '-') {
		registry = argv[1];
		argv[1] = argv[0];
		argv++;
		argc--;
	}

	struct ocre_shell_options given = {.index = 1};

	while ((opt = ocre_shell_next_option(&given, argc, argv, "+:u:", long_options)) != -1) {
		if (opt == 'u') {
			user = given.value;
		} else if (opt == 'p') {
			from_input = true;
		} else {
			ocre_shell_invalid_option(session, &given, opt, argv, long_options);
			return usage_login(session);
		}
	}

	if (!registry && given.index < argc) {
		registry = argv[given.index++];
	}

	if (!registry || !user || given.index < argc) {
		ocre_shell_message(session, "'%s login' needs the user and the registry\n\n", session->name);
		return usage_login(session);
	}

	if (!from_input && (session->io->in < 0 || !session->io->terminal)) {
		ocre_shell_message(session, "There is no terminal to ask for the password. Use '--password-stdin'\n");
		return -1;
	}

	if (from_input && (session->io->in < 0 || session->io->terminal)) {
		ocre_shell_message(session,
				   "The standard input is not a file or a pipe. Leave '--password-stdin' out\n");
		return -1;
	}

	return log_in(session, registry, user, from_input);
}

int ocre_shell_cmd_logout(const struct ocre_shell_session *session, int argc, char **argv)
{
	struct ocre_error error;

	if (argc != 2) {
		ocre_shell_message(session, "Usage: %s logout REGISTRY\n", session->name);
		ocre_shell_message(session, "\nRemoves the user and the password for a registry.\n");
		return -1;
	}

	return ocre_context_login(session->context, argv[1], NULL, NULL, &error)
		       ? ocre_shell_fail(session, "log out", &error)
		       : 0;
}
