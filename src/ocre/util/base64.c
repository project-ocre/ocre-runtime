/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>

#include "base64.h"

static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

char *ocre_util_base64_encode(const void *data, size_t size)
{
	const uint8_t *bytes = data;
	char *text = malloc((size + 2) / 3 * 4 + 1);
	char *out = text;

	if (!text) {
		return NULL;
	}

	for (size_t i = 0; i < size; i += 3) {
		const size_t left = size - i;
		const uint32_t bits = (uint32_t)bytes[i] << 16 | (left > 1 ? (uint32_t)bytes[i + 1] << 8 : 0) |
				      (left > 2 ? bytes[i + 2] : 0);

		*out++ = digits[bits >> 18];
		*out++ = digits[bits >> 12 & 0x3f];
		*out++ = left > 1 ? digits[bits >> 6 & 0x3f] : '=';
		*out++ = left > 2 ? digits[bits & 0x3f] : '=';
	}

	*out = '\0';

	return text;
}

uint8_t *ocre_util_base64_decode(const char *text, size_t size, size_t *decoded_size)
{
	size_t padding = 0;

	while (padding < 2 && padding < size && text[size - 1 - padding] == '=') {
		padding++;
	}

	uint8_t *data = size % 4 ? NULL : malloc(size / 4 * 3 + 1);
	size_t count = 0;
	uint32_t bits = 0;

	for (size_t i = 0; data && i < size; i++) {
		const char *digit = i >= size - padding ? digits : text[i] ? strchr(digits, text[i]) : NULL;

		if (!digit) {
			free(data);
			return NULL;
		}

		bits = bits << 6 | (uint32_t)(digit - digits);

		if (i % 4 == 3) {
			data[count++] = bits >> 16 & 0xff;
			data[count++] = bits >> 8 & 0xff;
			data[count++] = bits & 0xff;
		}
	}

	if (data) {
		*decoded_size = count - padding;
		data[*decoded_size] = '\0';
	}

	return data;
}
