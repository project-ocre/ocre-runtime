/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <string.h>

#include "detach_keys.h"

#define CTRL "ctrl-"

int ocre_util_detach_keys_parse(struct ocre_detach_keys *keys, const char *text)
{
	*keys = (struct ocre_detach_keys){0};

	if (!text) {
		text = OCRE_DETACH_KEYS_DEFAULT;
	}

	for (;;) {
		if (keys->count == OCRE_DETACH_KEYS_MAX) {
			return -1;
		}

		if (!strncmp(text, CTRL, strlen(CTRL))) {
			const char c = text[strlen(CTRL)];

			if (!c || !strchr("abcdefghijklmnopqrstuvwxyz@[\\]^_", c)) {
				return -1;
			}

			keys->keys[keys->count++] = (char)(c & 0x1f);
			text += strlen(CTRL) + 1;
		} else if (*text != ',' && isgraph((unsigned char)*text)) {
			keys->keys[keys->count++] = *text++;
		} else {
			return -1;
		}

		if (!*text) {
			return 0;
		}

		if (*text++ != ',') {
			return -1;
		}
	}
}

static bool is_beginning(const struct ocre_detach_keys *keys)
{
	for (size_t i = 0; i < keys->pending_len; i++) {
		/* It does not matter if Caps Lock is on */

		if (tolower((unsigned char)keys->pending[i]) != tolower((unsigned char)keys->keys[i])) {
			return false;
		}
	}

	return true;
}

bool ocre_util_detach_keys_match(struct ocre_detach_keys *keys, const char *input, size_t len, char *output,
				 size_t *output_len)
{
	*output_len = 0;

	for (size_t i = 0; i < len; i++) {
		keys->pending[keys->pending_len++] = input[i];

		/* It was something else, so the container gets it. But the keys could begin later. */

		while (!is_beginning(keys)) {
			output[(*output_len)++] = keys->pending[0];
			memmove(keys->pending, keys->pending + 1, --keys->pending_len);
		}

		if (keys->pending_len == keys->count) {
			keys->pending_len = 0;
			return true;
		}
	}

	return false;
}
