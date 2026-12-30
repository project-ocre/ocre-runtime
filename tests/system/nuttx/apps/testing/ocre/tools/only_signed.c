/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* "only_signed on" does the same as CONFIG_OCRE_ONLY_SIGNED_IMAGES, until "only_signed off". So the tests do not need
 * another firmware for this option. In NuttX, this program has the same memory as ocred.
 */

#include <string.h>

#include "oci/keys.h"

int main(int argc, char *argv[])
{
	if (argc != 2) {
		return 1;
	}

	ocre_oci_keys_require(!strcmp(argv[1], "on"));

	return 0;
}
