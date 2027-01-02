/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* A firmware without gzip. This layer.c replaces the one of the library. */

#include <unity.h>

#include <ocre/platform/config.h>

#undef CONFIG_OCRE_IMAGE_GZIP

#include "../../../../src/ocre/oci/layer.c"

#ifdef CONFIG_OCRE_IMAGE_GZIP
#error A header has defined the option again
#endif

#include "oci_fixture.h"

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_layers(void)
{
	struct layer_test test = {.media = OCRE_OCI_MEDIA_TAR};
	struct ocre_oci_files files = {0};
	struct bytes tar = {0};

	tar_add(&tar, '0', "a", "a");
	ASSERT_WORKS(read_layer(&test, &tar, &files));
	TEST_ASSERT_EQUAL_size_t(1, files.count);

	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	TEST_ASSERT_EQUAL_INT(-1, read_layer(&test, &tar, &files));
	TEST_ASSERT_EQUAL_STRING("Layer 1 is compressed with gzip, and this firmware cannot read it. Build the image "
				 "with 'compression=uncompressed'",
				 error_text);
	bytes_free(&test.tar);
	bytes_free(&tar);
	ocre_oci_files_free(&files);
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_layers);

	return UNITY_END();
}
