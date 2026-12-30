/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_H
#define OCRE_SHELL_H

#include <stdbool.h>

#include <ocre/ocre.h>

/**
 * @brief What the commands read from and write to, as file descriptors, and the program they are in
 *
 * There can be more than one at the same time, if the program runs the commands of several terminals.
 */
struct ocre_shell_io {
	int in; /**< What the user types. -1 if this is not possible. */

	/** Can be read, whatever is in it, or is closed, when the user does not want to wait for the command anymore.
	 * It must not block. -1 if there is no such thing, for example because Ctrl-C ends the whole program. */
	int cancel;

	bool prints;   /**< The standard output is a terminal, so only text can go there */
	bool terminal; /**< The user sees the messages and types, so tell them what they can do */
	int out;       /**< The result of the commands */
	int err;       /**< Messages for the user */

	/** What kind of program this is, such as "daemon". It is in the output of "ocre version". Can be NULL. */
	const char *mode;

	/** Called before the command if the user asks for the verbose mode. Can be NULL. */
	void (*set_verbose)(void);
};

/**
 * @brief Run a command of the Ocre command line
 *
 * @param ctx The context with the containers
 * @param io What to read from and write to
 * @param argc Number of arguments, including the name of the program
 * @param argv The arguments
 *
 * @return The exit status of the command, for who typed it: 0 on success, 1 on failure, 130 if the user did not want to
 * wait anymore, and 125 if "run" or "start" did not start the container. For "run" and "start" of a container that is
 * not detached, it is the exit code of the container, or 128 plus the reason if it was terminated. The list is in
 * docs/using/cli/ocre.md.
 */
int ocre_shell(struct ocre_context *ctx, const struct ocre_shell_io *io, int argc, char *argv[]);

#endif /* OCRE_SHELL_H */
