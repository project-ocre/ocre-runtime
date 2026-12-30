/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "command.h"

static void write_all(int fd, const char *data, size_t len)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written <= 0) {
			break;
		}

		data += written;
		len -= written;
	}
}

static void print(int fd, const char *format, va_list args)
{
	char buffer[128];
	char *text = buffer;
	va_list copy;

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
		}
	}

	if (len > 0) {
		write_all(fd, text, len);
	}

	if (text != buffer) {
		free(text);
	}
}

void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	print(session->io->out, format, args);
	va_end(args);
}

void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	print(session->io->err, format, args);
	va_end(args);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
void ocre_shell_print_warning(void *session, const char *text)
{
	ocre_shell_message(session, "Warning: %s\n", text);
}
