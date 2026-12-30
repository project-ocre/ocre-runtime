/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <string.h>

#include "text.h"

/* Returns the size of a character of UTF-8 with more than one byte, or 0 if it is not valid */

static size_t multibyte_size(const char *text, size_t size)
{
	static const uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
	const uint8_t first = (uint8_t)text[0];
	size_t len = 0;

	if (first >= 0xc0 && first < 0xe0) {
		len = 2;
	} else if (first >= 0xe0 && first < 0xf0) {
		len = 3;
	} else if (first >= 0xf0 && first < 0xf8) {
		len = 4;
	}

	if (!len || len > size) {
		return 0;
	}

	uint32_t value = first & (0x7f >> len);

	for (size_t i = 1; i < len; i++) {
		if (((uint8_t)text[i] & 0xc0) != 0x80) {
			return 0;
		}

		value = value << 6 | ((uint8_t)text[i] & 0x3f);
	}

	/* A longer form than necessary could hide a character from other checks */

	if (value < smallest[len] || value > 0x10ffff || (value >= 0xd800 && value < 0xe000)) {
		return 0;
	}

	return len;
}

bool ocre_oci_is_text(const char *text, size_t size)
{
	size_t len;

	for (size_t i = 0; i < size; i += len) {
		const uint8_t c = (uint8_t)text[i];

		if (c < ' ' || c == 0x7f) {
			return false;
		}

		len = c < 0x80 ? 1 : multibyte_size(text + i, size - i);

		/* From U+0080 to U+009F, there are more control characters */

		if (!len || (c == 0xc2 && (uint8_t)text[i + 1] < 0xa0)) {
			return false;
		}
	}

	return true;
}

int ocre_oci_clean_path(char *path)
{
	const char *in = path;
	char *out = path;

	while (*in) {
		const size_t len = strcspn(in, "/");

		if (len == 2 && in[0] == '.' && in[1] == '.') {
			return -1;
		}

		if (len && !(len == 1 && in[0] == '.')) {
			if (out != path) {
				*out++ = '/';
			}

			/* This never overtakes the input, because there was a '/' before it */

			memmove(out, in, len);
			out += len;
		}

		in += len;
		in += *in == '/';
	}

	*out = '\0';

	return 0;
}

char *ocre_oci_cut(char **text, const char *delimiters, char *delimiter)
{
	char *token = *text;
	char *in = token;
	char *out = token;

	while (*in && !strchr(delimiters, *in)) {
		if (*in == '\\' && in[1]) {
			in++;
		}

		*out++ = *in++;
	}

	*delimiter = *in;
	*text = *in ? in + 1 : NULL;
	*out = '\0';

	return token;
}
