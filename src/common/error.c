/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

LOG_MODULE_REGISTER(error, CONFIG_OCRE_LOG_LEVEL);

/* If there is no memory for the reason, then this is probably also the reason. It is never freed. */
static char no_memory[] = "Not enough memory";

/* Without control characters, because it can have a name from outside */
static char *make_text(const char *format, va_list args)
{
	va_list again;

	va_copy(again, args);

	const int len = vsnprintf(NULL, 0, format, args);
	char *text = len < 0 ? NULL : malloc(len + 1);

	if (text) {
		vsnprintf(text, len + 1, format, again);

		for (char *c = text; *c; c++) {
			if ((unsigned char)*c < ' ' || *c == 0x7f) {
				*c = '?';
			} else if ((unsigned char)*c == 0xc2 && (unsigned char)c[1] >= 0x80 &&
				   (unsigned char)c[1] < 0xa0) {
				/* From U+0080 to U+009F, there are more of them. One is the same as ESC and '['. */

				*c++ = '?';
				*c = '?';
			}
		}
	}

	va_end(again);

	return text;
}

void ocre_error_set(struct ocre_error *error, enum ocre_error_code code, const char *format, ...)
{
	va_list args;

	/* It can come from a runtime engine, a driver, or another process. The last one is OCRE_ERROR_FAILED. */

	if (code <= OCRE_ERROR_NONE || code > OCRE_ERROR_FAILED) {
		code = OCRE_ERROR_FAILED;
	}

	va_start(args, format);
	char *text = make_text(format, args);
	va_end(args);

	text = text ? text : no_memory;

	LOG_DBG("%s", text);

	if (error && !error->code) {
		error->code = code;
		error->text = text;
	} else if (text != no_memory) {
		free(text);
	}
}

void ocre_error_add_line(struct ocre_error *error, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	char *line = make_text(format, args);
	va_end(args);

	LOG_DBG("%s", line ? line : no_memory);

	/* Without memory, the first lines have to be enough */

	if (line && error && error->code && error->text != no_memory) {
		const size_t len = strlen(error->text);
		char *text = realloc(error->text, len + strlen(line) + 2);

		if (text) {
			text[len] = '\n';
			strcpy(text + len + 1, line);
			error->text = text;
		}
	}

	free(line);
}

void ocre_error_clear(struct ocre_error *error)
{
	if (!error) {
		return;
	}

	if (error->text != no_memory) {
		free(error->text);
	}

	*error = (struct ocre_error){0};
}
