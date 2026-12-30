/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The option CONFIG_OCRE_ONLY_SIGNED_IMAGES: without a key, everything is refused */

#include <stdio.h>
#include <string.h>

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

/* The code only sees the option if it has the same name as in the configuration of the system. With another one, a
 * firmware would accept everything.
 */
static void test_name_of_option(void)
{
	static const char *const files[] = {OCRE_ROOT "/nuttx/ocre/Kconfig", OCRE_ROOT "/zephyr/Kconfig"};

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		char line[256];
		bool found = false;
		FILE *file = fopen(files[i], "r");

		TEST_ASSERT_NOT_NULL_MESSAGE(file, files[i]);

		while (fgets(line, sizeof(line), file)) {
			found = found || !strcmp(line, "config OCRE_ONLY_SIGNED_IMAGES\n");
		}

		fclose(file);
		TEST_ASSERT_TRUE_MESSAGE(found, files[i]);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_directory);
	RUN_TEST(test_name_of_option);
	return UNITY_END();
}
