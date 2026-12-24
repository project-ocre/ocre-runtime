/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_COMMAND_H
#define OCRE_SHELL_COMMAND_H

#include <ocre/ocre.h>
#include <ocre/shell/shell.h>

/* What all the commands need */
struct ocre_shell_session {
	struct ocre_context *context;
	const struct ocre_shell_io *io;
	const char *name; /* Of the program */
};

struct ocre_command {
	char *name;
	int (*func)(const struct ocre_shell_session *session, int argc, char **argv);
};

/* Write the result of a command. Do not use printf(), because on Zephyr it always goes to the console. */
void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/* Write a message for the user, such as an error */
void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

#endif /* OCRE_SHELL_COMMAND_H */
