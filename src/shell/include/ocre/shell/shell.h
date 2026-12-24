/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_H
#define OCRE_SHELL_H

#include <ocre/ocre.h>

/**
 * @brief Where the commands write to, as file descriptors
 *
 * On Zephyr, there can be more than one shell at the same time, such as the console and telnet.
 */
struct ocre_shell_io {
	int out; /**< The result of the commands */
	int err; /**< Messages for the user */
};

/**
 * @brief Run a command of the Ocre command line
 *
 * @param ctx The context with the containers
 * @param io Where to write to
 * @param argc Number of arguments, including the name of the program
 * @param argv The arguments
 *
 * @return Zero on success
 */
int ocre_shell(struct ocre_context *ctx, const struct ocre_shell_io *io, int argc, char *argv[]);

#endif /* OCRE_SHELL_H */
