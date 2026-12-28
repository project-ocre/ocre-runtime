/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_COMMAND_H
#define OCRE_SHELL_COMMAND_H

#include <stdbool.h>
#include <string.h>

#include <ocre/ocre.h>
#include <ocre/shell/shell.h>

/* What the user gets as the exit status of a command that failed. The numbers are the ones of other container engines.
 * Check docs/using/cli/ocre.md.
 */
#define OCRE_SHELL_FAILED      1
#define OCRE_SHELL_NOT_STARTED 125 /* 'run' and 'start': this is not the exit code of the container */
#define OCRE_SHELL_CANCELLED   130 /* The same as for a program that Ctrl-C ends */

/* What all the commands need */
struct ocre_shell_session {
	struct ocre_context *context;
	const struct ocre_shell_io *io;
	const char *name;	      /* Of the program */
	struct ocre_container **held; /* The container that the command uses. Released after the command. */
};

/* A command returns zero on success, a negative number on failure, or the exit status for the user if it is another
 * one than OCRE_SHELL_FAILED. Its first argument is its own name.
 */
struct ocre_command {
	const char *name;
	int (*func)(const struct ocre_shell_session *session, int argc, char **argv);
};

/* The groups of commands. The first argument is ignored, and the second one is the name of the command. */
int ocre_shell_cmd_container(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_image(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_volume(const struct ocre_shell_session *session, int argc, char **argv);

/* The commands of 'container' that are not in container.c */
int ocre_shell_cmd_container_attach(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_container_create_run(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_container_kill(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_container_logs(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_container_ps(const struct ocre_shell_session *session, int argc, char **argv);
int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv);

/* Find a container. It can be removed at any time, by itself or by another shell, but the pointer is valid until the
 * end of the command, or until the next call. Returns NULL if there is no such container, after telling the user.
 */
struct ocre_container *ocre_shell_find_container(const struct ocre_shell_session *session, const char *id);

/* Returns false, and tells the user, if a name is not valid. The kind is for the message, such as "image ID". */
bool ocre_shell_check_name(const struct ocre_shell_session *session, const char *kind, const char *name);

/* Write the result of a command. Do not use printf(): the program can run commands for several terminals, and printf()
 * always writes to its own one.
 */
void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/* Write a message for the user, such as an error */
void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/* Tell the user why a command has failed, and clear the error. The action is what the command does, such as "pause
 * container". Returns what a command returns on failure.
 */
static inline int ocre_shell_fail(const struct ocre_shell_session *session, const char *action,
				  struct ocre_error *error)
{
	ocre_shell_message(session, "Failed to %s: %s\n", action, error->text);
	ocre_error_clear(error);

	return -1;
}

/* If the first argument of a command is '--porcelain', remove it and return true. Then the command prints its list for
 * a program: only the entries, with one tab between the fields. The format is in docs/using/cli/ocre.md,
 * and scripts depend on it: new fields can only be added at the end of a line.
 */
static inline bool ocre_shell_take_porcelain(int *argc, char ***argv)
{
	if (*argc < 2 || strcmp((*argv)[1], "--porcelain") != 0) {
		return false;
	}

	(*argc)--;
	(*argv)++;

	return true;
}

/* The exit code of a container as the user sees it. Same as the POSIX shell and other container engines: 128 + signal
 * if it was terminated.
 */
static inline int ocre_shell_exit_code(int exit_status)
{
	return OCRE_WIFSIGNALED(exit_status) ? 128 + OCRE_WTERMSIG(exit_status) : OCRE_WEXITSTATUS(exit_status);
}

#endif /* OCRE_SHELL_COMMAND_H */
