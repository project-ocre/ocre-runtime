/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <getopt.h>
#include <unistd.h>

#include <zephyr/shell/shell.h>

#include <ocre/platform/writer.h>
#include <ocre/shell/zephyr.h>

static void write_to_shell(void *arg, const void *data, size_t len)
{
	shell_fprintf(arg, SHELL_NORMAL, "%.*s", (int)len, (const char *)data);
}

int ocre_shell_zephyr(struct ocre_context *ctx, const struct shell *sh, size_t argc, char **argv)
{
	int fd = ocre_platform_open_writer(write_to_shell, (void *)sh);
	if (fd < 0) {
		shell_error(sh, "Failed to open the output: errno=%d", errno);
		return -1;
	}

	const struct ocre_shell_io io = {.in = -1, .out = fd, .err = fd};

	/* The shell only does this for the commands that run in its own thread, and the ones from MCUmgr do not */

	optind = 1;

	int rc = ocre_shell(ctx, &io, argc, argv);

	close(fd);

	return rc;
}
