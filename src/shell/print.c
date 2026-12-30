/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "command.h"

/* Returns 0, or why something is missing, as in errno */
static int write_all(int fd, const char *data, size_t len)
{
	while (len) {
		const ssize_t written = write(fd, data, len);

		if (written > 0) {
			data += written;
			len -= written;
			continue;
		}

		if (!written) {
			return EIO;
		}

		if (errno == EINTR) {
			continue;
		}

		/* The program that reads it can have made this not block. If it is gone, the next try fails. */

		struct pollfd pfd = {.fd = fd, .events = POLLOUT};

		if (errno != EAGAIN || (poll(&pfd, 1, -1) < 0 && errno != EINTR) || (pfd.revents & POLLNVAL)) {
			return errno;
		}
	}

	return 0;
}

static int print(int fd, const char *format, va_list args)
{
	char buffer[128];
	char *text = buffer;
	va_list copy;
	int error = 0;

	va_copy(copy, args);
	int len = vsnprintf(buffer, sizeof(buffer), format, copy);
	va_end(copy);

	if (len >= (int)sizeof(buffer)) {
		text = malloc(len + 1);
		if (text) {
			vsnprintf(text, len + 1, format, args);
		} else {
			/* Better than nothing */

			text = buffer;
			len = sizeof(buffer) - 1;
			error = ENOMEM;
		}
	}

	if (len > 0) {
		const int write_error = write_all(fd, text, len);

		error = write_error ? write_error : error;
	}

	if (text != buffer) {
		free(text);
	}

	return error;
}

void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
{
	va_list args;

	va_start(args, format);

	const int error = print(session->io->out, format, args);

	*session->output_error = *session->output_error ? *session->output_error : error;
	va_end(args);
}

void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	print(session->io->err, format, args);
	va_end(args);
}

void ocre_shell_print_warning(void *session, const char *text)
{
	ocre_shell_message(session, "Warning: %s\n", text);
}
