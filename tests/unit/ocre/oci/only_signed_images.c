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

#ifndef CONFIG_OCRE_ONLY_SIGNED_IMAGES
#define CONFIG_OCRE_ONLY_SIGNED_IMAGES 1
#endif

#include "oci/keys.c"

#include "files.h"
#include "skipped.h"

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

#ifndef OCRE_TEST_BOARD_DIRECTORY

/* The code only sees an option if it has the same name as in the configuration of the system. With another one, a
 * firmware would accept everything.
 */
static void test_name_of_option(void)
{
	static const char *const files[] = {"nuttx/ocre/Kconfig", "zephyr/Kconfig"};
	static const char *const names[] = {"\nconfig OCRE_ONLY_SIGNED_IMAGES\n", "\nconfig OCRE_SIGNATURE_P384\n",
					    "\nconfig OCRE_SIGNATURE_P521\n"};

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		char *text = read_repository_file(files[i], NULL);

		for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
			TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, names[k]), files[i]);
		}

		free(text);
	}
}

#else
SKIPPED_TEST(test_name_of_option, "It only reads two files of the repository, which are the same for all the systems")
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_directory);
	RUN_TEST(test_name_of_option);
	return UNITY_END();
}
