/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>
#include <unistd.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include <ocre/platform/stream.h>
#include <ocre/shell/zephyr.h>

static bool write_to_shell(void *arg, const void *data, size_t len)
{
	const char *text = data;

	/* The format ends a string at a zero byte, so each of them is written by itself */

	while (len) {
		const char *zero = memchr(text, '\0', len);
		const size_t part = zero ? (size_t)(zero - text) : len;

		if (part) {
			shell_fprintf(arg, SHELL_NORMAL, "%.*s", (int)part, text);
		}

		if (zero) {
			shell_fprintf(arg, SHELL_NORMAL, "%c", '\0');
		}

		text += part + (zero ? 1 : 0);
		len -= part + (zero ? 1 : 0);
	}

	return true;
}

/* While a command runs, its shell does not read what the user types */
static ssize_t read_from_shell(void *arg, void *data, size_t size)
{
	size_t len = 0;
	const struct shell *sh = arg;

	return sh->iface->api->read(sh->iface, data, size, &len) ? 0 : len;
}

int ocre_shell_zephyr(struct ocre_context *ctx, const struct shell *sh, size_t argc, char **argv)
{
	/* MCUmgr runs the command in another thread. Then there is no user who could type something. */

	const bool terminal = k_current_get() == sh->ctx->tid;
	const struct ocre_platform_stream functions = {
		.write = write_to_shell,
		.read = terminal ? read_from_shell : NULL,
		.arg = (void *)sh,
	};

	int fd = ocre_platform_open_stream(&functions);
	if (fd < 0) {
		shell_error(sh, "Failed to open the output: errno=%d", errno);
		return 1;
	}

	const struct ocre_shell_io io = {
		.in = terminal ? fd : -1,
		.interrupt = terminal ? fd : -1,
		.terminal = terminal,
		.out = fd,
		.err = fd,
		.mode = "firmware",
	};

	int rc = ocre_shell(ctx, &io, argc, argv);

	close(fd);

	return rc;
}
