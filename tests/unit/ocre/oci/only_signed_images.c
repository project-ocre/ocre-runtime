/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The option CONFIG_OCRE_ONLY_SIGNED_IMAGES: without a key, everything is refused */

#include <unity.h>

#include "oci/keys.c"

static struct ocre_oci_keys keys;

void setUp(void)
{
}

void tearDown(void)
{
	ocre_oci_keys_free(&keys);
}

static void test_no_directory(void)
{
	struct ocre_error error = {0};

	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_keys_read("/does/not/exist", &keys, &error));
	TEST_ASSERT_EQUAL_STRING("Only signed images are accepted, but there is no key in '/does/not/exist/trust'",
				 error.text);
	ocre_error_clear(&error);

	/* The caller does not want to know why */

	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_keys_read("/does/not/exist", &keys, NULL));
	ocre_oci_keys_warn("/does/not/exist");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_directory);
	return UNITY_END();
}
