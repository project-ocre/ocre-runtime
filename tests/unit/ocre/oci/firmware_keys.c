/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The keys in a firmware. The build of the test has two of them, as with OCRE_TRUST_FILES. */

#include <unity.h>

/* The firmware of the boards already has these, with its own keys */

#define ocre_oci_keys_read	   firmware_keys_read
#define ocre_oci_keys_require	   firmware_keys_require
#define ocre_oci_keys_are_required firmware_keys_are_required
#define ocre_oci_keys_warn	   firmware_keys_warn
#define ocre_oci_keys_free	   firmware_keys_free

/* And on Zephyr, the name of the messages is a global variable */

#define oci_keys		   firmware_keys

#include "oci/keys.c"

static struct ocre_oci_keys keys;

void setUp(void)
{
}

void tearDown(void)
{
	ocre_oci_keys_free(&keys);
}

static void test_keys(void)
{
	struct ocre_error error = {0};

	/* They are there without any file, and nobody can remove them there */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_oci_keys_read("/does/not/exist", &keys, &error), error.text);
	TEST_ASSERT_EQUAL_size_t(2, keys.count);
	TEST_ASSERT_EQUAL_STRING("firmware", keys.keys[0].name);
	TEST_ASSERT_EQUAL_STRING("firmware", keys.keys[1].name);
	TEST_ASSERT_NOT_EQUAL(0, memcmp(keys.keys[0].point, keys.keys[1].point, sizeof(keys.keys[0].point)));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_keys);
	return UNITY_END();
}
