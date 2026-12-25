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
 * On Zephyr, there can be more than one shell at the same time, such as the console and telnet.
 */
struct ocre_shell_io {
	int in;	       /**< What the user types. -1 if this is not possible. */
	int interrupt; /**< Where Ctrl-C comes from, if it does not end the whole program. Otherwise -1. */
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
 * @return Zero on success
 */
int ocre_shell(struct ocre_context *ctx, const struct ocre_shell_io *io, int argc, char *argv[]);

#endif /* OCRE_SHELL_H */
