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
#include <ocre/shell/shell.h>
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

/* What the user types while a short command runs is for the next one */
#define CANCEL_AFTER_MS 1000
#define CTRL_C		0x03

/* While a command runs, its shell does not read what the user types */
static ssize_t read_from_shell(void *arg, void *data, size_t size)
{
	size_t len = 0;
	const struct shell *sh = arg;

	return sh->iface->api->read(sh->iface, data, size, &len) ? 0 : len;
}

struct cancel {
	const struct shell *sh;
	int64_t start_time;
};

/* Ctrl-C means that the user does not want to wait anymore. It is not possible to look for it without reading the other
 * keys, and they are lost.
 */
static ssize_t read_cancel(void *arg, void *data, size_t size)
{
	const struct cancel *cancel = arg;

	if (k_uptime_get() - cancel->start_time < CANCEL_AFTER_MS) {
		return 0;
	}

	const ssize_t len = read_from_shell((void *)cancel->sh, data, size);

	return len > 0 && !memchr(data, CTRL_C, len) ? 0 : len;
}

int ocre_shell_zephyr(const struct shell *sh, size_t argc, char **argv)
{
	/* MCUmgr runs the command in another thread. Then there is no user who could type something. */

	const bool terminal = k_current_get() == sh->ctx->tid;
	const struct ocre_platform_stream functions = {
		.write = write_to_shell,
		.read = terminal ? read_from_shell : NULL,
		.arg = (void *)sh,
	};

	struct cancel cancel = {.sh = sh, .start_time = k_uptime_get()};
	const struct ocre_platform_stream cancel_functions = {
		.write = write_to_shell,
		.read = read_cancel,
		.arg = &cancel,
	};

	int rc = 1;
	const int fd = ocre_platform_open_stream(&functions);
	const int cancel_fd = terminal ? ocre_platform_open_stream(&cancel_functions) : -1;

	if (fd < 0 || (terminal && cancel_fd < 0)) {
		shell_error(sh, "Failed to open the terminal: errno=%d", errno);
		goto finish;
	}

	const struct ocre_shell_io io = {
		.in = terminal ? fd : -1,
		.cancel = cancel_fd,
		.terminal = terminal,
		.out = fd,
		.err = fd,
		.mode = "monolithic",
	};

	/* This is the context of the client. Without memory for it, there is no other error. */

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	if (!context) {
		shell_error(sh, "Not enough memory");
		goto finish;
	}

	rc = ocre_shell(context, &io, argc, argv);

	ocre_destroy_context(context);

finish:
	if (cancel_fd >= 0) {
		close(cancel_fd);
	}

	if (fd >= 0) {
		close(fd);
	}

	return rc;
}
