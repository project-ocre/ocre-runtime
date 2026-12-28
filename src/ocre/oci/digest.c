/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "digest.h"

int ocre_oci_digest_parse(const char *text, uint8_t *digest)
{
	static const char prefix[] = "sha256:";
	static const char digits[] = "0123456789abcdef";

	if (strncmp(text, prefix, sizeof(prefix) - 1)) {
		return -1;
	}

	text += sizeof(prefix) - 1;

	for (int i = 0; i < 2 * OCRE_OCI_DIGEST_SIZE; i++) {
		const char *digit = text[i] ? strchr(digits, text[i]) : NULL;

		if (!digit) {
			return -1;
		}

		const uint8_t value = (uint8_t)(digit - digits);

		digest[i / 2] = i % 2 ? digest[i / 2] | value : (uint8_t)(value << 4);
	}

	return text[2 * OCRE_OCI_DIGEST_SIZE] ? -1 : 0;
}
