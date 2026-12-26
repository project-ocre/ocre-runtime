/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/random.h>

#include "unique_random_id.h"

static char nibble_to_hex(char nibble)
{
	return nibble < 10 ? '0' + nibble : 'a' + nibble - 10;
}

int ocre_util_generate_random_id(char id[OCRE_RANDOM_ID_SIZE])
{
	if (ocre_platform_random(id, OCRE_RANDOM_ID_SIZE - 1)) {
		return -1;
	}

	for (int i = 0; i < OCRE_RANDOM_ID_SIZE - 1; i++) {
		id[i] = nibble_to_hex(id[i] & 0xf);
	}

	id[OCRE_RANDOM_ID_SIZE - 1] = '\0';

	return 0;
}
