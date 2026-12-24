/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include <ocre/ocre.h>
#include <ocre/shell/zephyr.h>

extern struct ocre_context *ocre_global_context;

static int cmd_ocre_shell(const struct shell *sh, size_t argc, char **argv)
{
	return ocre_shell_zephyr(ocre_global_context, sh, argc, argv);
}

SHELL_CMD_REGISTER(ocre, NULL, "Ocre Runtime management", cmd_ocre_shell);
