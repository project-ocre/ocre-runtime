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

/* A terminal can stop to take the output at any moment, for example if the program at the other end of SSH is
 * suspended. After this time, the output is thrown away until it takes some again. So nobody has to wait longer for
 * this terminal to stop or kill a container. A bad Wi-Fi connection can need some seconds to repeat what was lost, and
 * then nothing must be missing. After 10 seconds, the SSH server of Zephyr closes a connection that takes nothing. Then
 * the command ends, as after Ctrl-C.
 */
#define STUCK_AFTER_MS 5000

/* How often to look, if the shell does not tell that there is place again */
#define WAIT_MS	       50

struct terminal {
	const struct shell *sh;
	bool stuck;

	/* A container reads what the user types. This is in the thread of the server, and only one can read it. So this
	 * one also looks for the end, for who waits for the command.
	 */
	atomic_t in_use;
	atomic_t cancelled;
};

/* The functions of Zephyr wait without a limit. Returns false if the rest was thrown away. */
static bool write_part(struct terminal *terminal, const char *data, size_t len)
{
	const struct shell *sh = terminal->sh;
	int64_t last_time = k_uptime_get();

	while (len) {
		size_t written = 0;

		if (sh->iface->api->write(sh->iface, data, len, &written)) {
			return false;
		}

		if (written) {
			data += written;
			len -= written;
			terminal->stuck = false;
			last_time = k_uptime_get();
			continue;
		}

		if (terminal->stuck || k_uptime_get() - last_time >= STUCK_AFTER_MS) {
			terminal->stuck = true;
			return false;
		}

		k_event_wait(&sh->ctx->signal_event, SHELL_SIGNAL_TXDONE, false, K_MSEC(WAIT_MS));
		k_event_clear(&sh->ctx->signal_event, SHELL_SIGNAL_TXDONE);
	}

	return true;
}

static bool write_to_shell(void *arg, const void *data, size_t len)
{
	const char *text = data;
	struct terminal *terminal = arg;
	const struct shell *sh = terminal->sh;

	/* The messages of the log go to the same terminal. This is the lock that shell_fprintf() uses. */

	if (k_sem_take(&sh->ctx->lock_sem, K_MSEC(STUCK_AFTER_MS))) {
		return true;
	}

	bool success = true;

	while (len && success) {
		const char *end = sh->shell_flag == SHELL_FLAG_OLF_CRLF ? memchr(text, '\n', len) : NULL;
		const size_t part = end ? (size_t)(end - text) : len;

		success = write_part(terminal, text, part) && (!end || write_part(terminal, "\r\n", 2));

		text += part + (end ? 1 : 0);
		len -= part + (end ? 1 : 0);
	}

	k_sem_give(&sh->ctx->lock_sem);

	return true;
}

/* What the user types while a short command runs is for the next one */
#define CANCEL_AFTER_MS 1000
#define CTRL_C		0x03

/* While a command runs, its shell does not read what the user types */
static ssize_t read_from_shell(const struct terminal *terminal, void *data, size_t size)
{
	size_t len = 0;
	const struct shell *sh = terminal->sh;

	/* An error means that the terminal is gone, for example because the connection of SSH was lost. The shell only
	 * ends after its command, and nobody can log in again before that.
	 */

	const int error = sh->iface->api->read(sh->iface, data, size, &len);

	return error ? error : (ssize_t)len;
}

/* For a container, or for who is attached to one */
static ssize_t read_input(void *arg, void *data, size_t size)
{
	struct terminal *terminal = arg;

	/* Without logs, a container cannot read it, and then nobody else looks for Ctrl-C */

	atomic_set(&terminal->in_use, CONFIG_OCRE_CONTAINER_LOG_SIZE > 0);

	const ssize_t len = read_from_shell(terminal, data, size);

	if (len < 0 || memchr(data, CTRL_C, len)) {
		atomic_set(&terminal->cancelled, true);
	}

	return len;
}

struct cancel {
	struct terminal *terminal;
	int64_t start_time;
};

/* Ctrl-C means that the user does not want to wait anymore, and so does a terminal that is gone. It is not possible to
 * look for it without reading the other keys, and they are lost.
 */
static ssize_t read_cancel(void *arg, void *data, size_t size)
{
	const struct cancel *cancel = arg;

	if (atomic_cas(&cancel->terminal->cancelled, true, false)) {
		/* After this, the container does not read anymore, and the user can also cancel what comes next */

		atomic_set(&cancel->terminal->in_use, false);
		*(char *)data = CTRL_C;
		return 1;
	}

	if (atomic_get(&cancel->terminal->in_use) || k_uptime_get() - cancel->start_time < CANCEL_AFTER_MS) {
		return 0;
	}

	const ssize_t len = read_from_shell(cancel->terminal, data, size);

	return len > 0 && !memchr(data, CTRL_C, len) ? 0 : len;
}

int ocre_shell_zephyr(const struct shell *sh, size_t argc, char **argv)
{
	/* MCUmgr runs the command in another thread. Then there is no user who could type something. */

	const bool has_user = k_current_get() == sh->ctx->tid;
	struct terminal terminal = {.sh = sh};
	const struct ocre_platform_stream functions = {
		.write = write_to_shell,
		.read = has_user ? read_input : NULL,
		.arg = &terminal,
	};

	struct cancel cancel = {.terminal = &terminal, .start_time = k_uptime_get()};
	const struct ocre_platform_stream cancel_functions = {
		.write = write_to_shell,
		.read = read_cancel,
		.arg = &cancel,
	};

	int rc = 1;
	const int fd = ocre_platform_open_stream(&functions);
	const int cancel_fd = has_user ? ocre_platform_open_stream(&cancel_functions) : -1;

	if (fd < 0 || (has_user && cancel_fd < 0)) {
		shell_error(sh, "Failed to open the terminal: errno=%d", errno);
		goto finish;
	}

	const struct ocre_shell_io io = {
		.in = has_user ? fd : -1,
		.cancel = cancel_fd,
		/* Also with MCUmgr, which sends text */
		.prints = true,
		.terminal = has_user,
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
