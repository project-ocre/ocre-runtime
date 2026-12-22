/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include <getopt.h>

#include <ocre/ocre.h>
#include <ocre/shell/shell.h>

extern struct ocre_context *ocre_global_context;

static int cmd_ocre_shell(const struct shell *sh, size_t argc, char **argv)
{
	ocre_shell_set_mode("daemonless");

	return ocre_shell(ocre_global_context, argc, argv);
}

SHELL_CMD_REGISTER(ocre, NULL, "Ocre Runtime management", cmd_ocre_shell);
