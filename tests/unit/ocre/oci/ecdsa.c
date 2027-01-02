/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The signatures alone, with OpenSSL. NuttX and Zephyr run the same tests with Mbed TLS, in tests/system/lib.c. */

#include "../../../signatures/signatures.h"

void setUp(void)
{
}

void tearDown(void)
{
}

int main(void)
{
	UNITY_BEGIN();
	run_signature_tests();
	return UNITY_END();
}
