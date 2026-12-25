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
	const char *name;	      /* Of the program */
	struct ocre_container **held; /* The container that the command uses. Released after the command. */
};

struct ocre_command {
	char *name;
	int (*func)(const struct ocre_shell_session *session, int argc, char **argv);
};

/* Find a container. It can be removed at any time, by itself or by another shell, but the pointer is valid until the
 * end of the command, or until the next call. Returns NULL if there is no such container.
 */
struct ocre_container *ocre_shell_get_container(const struct ocre_shell_session *session, const char *id);

/* Write the result of a command. Do not use printf(), because on Zephyr it always goes to the console. */
void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/* Write a message for the user, such as an error */
void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

#endif /* OCRE_SHELL_COMMAND_H */
