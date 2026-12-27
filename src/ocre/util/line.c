/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "line.h"

#define CTRL_D	  0x04
#define BACKSPACE 0x08
#define DELETE	  0x7f

static size_t set_echo(char *echo, const char *text)
{
	const size_t len = strlen(text);

	memcpy(echo, text, len);

	return len;
}

bool ocre_util_line_type(struct ocre_line *line, char c, char *echo, size_t *echo_len)
{
	/* Some terminals send more than one character for the Enter key: "\r\n", or "\r\0" with telnet */

	const bool ignored = c == '\0' || (c == '\n' && line->after_return);

	line->after_return = c == '\r';
	*echo_len = 0;

	if (ignored) {
		return false;
	}

	if (c == '\r' || c == '\n') {
		*echo_len = set_echo(echo, "\n");
		line->text[line->len++] = '\n';
		return true;
	}

	if (c == CTRL_D) {
		return true;
	}

	if (c == BACKSPACE || c == DELETE) {
		if (!line->len) {
			return false;
		}

		/* A character can have more than one byte in UTF-8 */

		do {
			line->len--;
		} while (line->len && (line->text[line->len] & 0xc0) == 0x80);

		*echo_len = set_echo(echo, "\b \b");
		return false;
	}

	/* Leave room for the end of the line */

	if (line->len == OCRE_LINE_MAX - 1) {
		return false;
	}

	line->text[line->len++] = c;

	/* The others would move the cursor or change the colors */

	if ((unsigned char)c >= ' ' || c == '\t') {
		echo[0] = c;
		*echo_len = 1;
	}

	return false;
}
