/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_ZEPHYR_H
#define OCRE_SHELL_ZEPHYR_H

#include <zephyr/shell/shell.h>

#include <ocre/shell/shell.h>

/**
 * @brief Run a command of the Ocre command line from a command of the Zephyr shell
 *
 * There can be several shells, for example the console and telnet. The result is written to the one where the command
 * was typed.
 *
 * @param ctx The context with the containers
 * @param sh The shell
 * @param argc Number of arguments, including the name of the command
 * @param argv The arguments
 *
 * @return The exit status of the command, as in ocre_shell()
 */
int ocre_shell_zephyr(struct ocre_context *ctx, const struct shell *sh, size_t argc, char **argv);

#endif /* OCRE_SHELL_ZEPHYR_H */
