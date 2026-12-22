/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

/**
 * @brief Set the mode that is displayed by the version command
 *
 * The command line can be used in different ways, for example with or without a daemon. This tells the user which one
 * it is. By default, no mode is displayed.
 *
 * @param mode Name of the mode, or NULL to not display it. It is not copied, so it must stay valid.
 */
void ocre_shell_set_mode(const char *mode);

/**
 * @brief Set what to do if the user asks for the verbose mode
 *
 * @param callback Called before the command is executed, if the option -v is used. Can be NULL.
 */
void ocre_shell_set_verbose_callback(void (*callback)(void));

int ocre_shell(struct ocre_context *ctx, int argc, char *argv[]);
