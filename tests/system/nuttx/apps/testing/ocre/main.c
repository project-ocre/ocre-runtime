/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/config.h>

#include <preload.h>

#include "tests.h"

/* The first program that NuttX starts. Everything is in a tmpfs, that the board mounts at /tmp. */
int main(void)
{
	if (ocre_firmware_preload(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY)) {
		return 1;
	}

	return ocre_test_suite();
}
