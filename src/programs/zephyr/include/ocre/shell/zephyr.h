/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_ZEPHYR_H
#define OCRE_SHELL_ZEPHYR_H

#include <stddef.h>

#include <zephyr/shell/shell.h>

#include <ocre/ocre.h>

/**
 * @brief Let the "ocre" command connect to the server
 *
 * Call this when the application starts, before ocre_shell_zephyr_serve(). A command that is typed in the meantime has
 * to wait. Without this, it fails.
 *
 * @return 0 on success, negative on failure. In this case errno is set.
 */
int ocre_shell_zephyr_listen(void);

/**
 * @brief Serve the "ocre" commands of all the shells
 *
 * It does not return, so it needs a thread, for example the main one.
 *
 * With CONFIG_OCRE_KEEP_CONTAINERS, it also starts the containers whose restart policy asks for it, after
 * CONFIG_OCRE_START_DELAY seconds: check ocre_context_start_at_boot(). With CONFIG_OCRE_REMOTE, it also starts the
 * remote control.
 *
 * @param context The context with the containers. The application can also use it itself.
 */
void ocre_shell_zephyr_serve(struct ocre_context *context);

/**
 * @brief Run a command of the Ocre command line from the shell of Zephyr
 *
 * Everything that the command tells the user, including the output of a container that is not detached, goes to the
 * shell where it was typed. With "ocre attach", the container also gets what is typed there.
 *
 * The command sends requests to ocre_shell_zephyr_serve(), and only waits for the answers.
 *
 * @param sh The shell
 * @param argc Number of arguments, including the name of the command
 * @param argv The arguments
 *
 * @return The exit status of the command, as in ocre_shell()
 */
int ocre_shell_zephyr(const struct shell *sh, size_t argc, char **argv);

#endif /* OCRE_SHELL_ZEPHYR_H */
