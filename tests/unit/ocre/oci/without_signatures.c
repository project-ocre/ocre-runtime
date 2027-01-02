/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* A firmware that cannot check signatures: an image that has one is an image like any other. This load.c replaces the
 * one of the library.
 */

/* On Zephyr, some of these define all the options again. So they have to be before the next lines. */

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/config.h>

#undef CONFIG_OCRE_SIGNATURE_P384
#undef CONFIG_OCRE_SIGNATURE_P521

#include "../../../../src/ocre/oci/load.c"

#if defined(CONFIG_OCRE_SIGNATURE_P384) || defined(CONFIG_OCRE_SIGNATURE_P521)
#error A header has defined the options again
#endif

#include "files.h"
#include "oci_fixture.h"

void setUp(void)
{
	tmp_dir_create();
}

void tearDown(void)
{
	tmp_dir_remove();
}

static bool has(const char *file)
{
	char name[100];

	snprintf(name, sizeof(name), "sha256-%s/%s", "383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d",
		 file);

	return tmp_exists(name);
}

static void test_load(void)
{
	static const char *const files[] = {"signed.tar.gz", "cosign.tar.gz"};
	static const char *const platforms[] = {"wasip1/wasm", NULL};
	const struct ocre_oci_load_options options = {
		.images_dir = tmp_dir,
		.config_dir = "/does/not/exist",
		.name = "hello:1.0",
		.platforms = platforms,
		.max_size = 1024 * 1024,
	};

	/* This changes nothing, because the configuration does not have such a firmware */

	ocre_oci_keys_require(true);
	TEST_ASSERT_FALSE(ocre_oci_keys_are_required());
	ocre_oci_keys_warn("/does/not/exist");

	for (int i = 0; i < 2; i++) {
		struct ocre_error error = {0};
		struct bytes tar = read_archive(files[i]);
		struct ocre_oci_load *load = ocre_oci_load_create(&options, &error);

		ASSERT_WORKS(check_error(load ? 0 : -1, &error));
		ASSERT_WORKS(check_error(ocre_oci_load_write(load, tar.data, tar.size, &error), &error));
		ASSERT_WORKS(check_error(ocre_oci_load_finish(load, &error), &error));
		ocre_oci_load_destroy(load);
		bytes_free(&tar);
		TEST_ASSERT_TRUE(has("manifest"));
		TEST_ASSERT_FALSE(has("signature"));
		tearDown();
		setUp();
	}
}

/* What the rest of the code gets */
static void test_functions(void)
{
	const uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {0};
	uint8_t subject[OCRE_OCI_DIGEST_SIZE];
	struct ocre_oci_descriptor bundle;
	struct ocre_oci_keys keys = {.count = 1};
	struct ocre_oci_signatures signatures = {.count = 1};

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_keys_read(tmp_dir, &keys, NULL));
	TEST_ASSERT_EQUAL_size_t(0, keys.count);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_read(tmp_dir, "x", &signatures));
	TEST_ASSERT_EQUAL_size_t(0, signatures.count);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_signature_explain(OCRE_OCI_NOT_SIGNED, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_signature_parse("{}", 2, subject, &bundle));
	ocre_oci_signatures_free(&signatures);
	ocre_oci_keys_free(&keys);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_load);
	RUN_TEST(test_functions);
	return UNITY_END();
}
