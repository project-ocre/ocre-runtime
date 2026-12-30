/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* "only_signed on" does the same as CONFIG_OCRE_ONLY_SIGNED_IMAGES, until "only_signed off". So the tests do not need
 * another firmware for this option.
 */

#include <string.h>

#include <zephyr/shell/shell.h>

#include "oci/keys.h"

static int cmd_only_signed(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(sh);
	ARG_UNUSED(argc);

	ocre_oci_keys_require(!strcmp(argv[1], "on"));

	return 0;
}

SHELL_CMD_ARG_REGISTER(only_signed, NULL, "on | off", cmd_only_signed, 2, 0);
