/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* A firmware with only one of the two types of keys. It is built one time for each. These files replace the ones of the
 * library.
 */

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <ocre/platform/config.h>

#ifdef ONLY_P384
#undef CONFIG_OCRE_SIGNATURE_P521
#define RIGHT_KEY    "trusted.pem"
#define RIGHT_BUNDLE "right\t"
#define OTHER_KEY    "other.pem"
#define OTHER_BUNDLE "other key\t"
#define RIGHT_NAME   "P-384"
#define OTHER_NAME   "P-521"
#define RIGHT_CURVE  OCRE_PLATFORM_ECDSA_P384
#define OTHER_CURVE  OCRE_PLATFORM_ECDSA_P521
#else
#undef CONFIG_OCRE_SIGNATURE_P384
#define RIGHT_KEY    "other.pem"
#define RIGHT_BUNDLE "other key\t"
#define OTHER_KEY    "trusted.pem"
#define OTHER_BUNDLE "right\t"
#define RIGHT_NAME   "P-521"
#define OTHER_NAME   "P-384"
#define RIGHT_CURVE  OCRE_PLATFORM_ECDSA_P521
#define OTHER_CURVE  OCRE_PLATFORM_ECDSA_P384
#endif

#include "../../../../src/ocre/oci/keys.c"
#include "../../../../src/ocre/oci/signature.c"

#if defined(CONFIG_OCRE_SIGNATURE_P384) && defined(CONFIG_OCRE_SIGNATURE_P521)
#error A header has defined the options again
#endif

#include "oci_fixture.h"

#define IMAGE "sha256:383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

static struct ocre_oci_keys keys;
static struct ocre_oci_signatures signatures;

void setUp(void)
{
}

void tearDown(void)
{
	ocre_oci_keys_free(&keys);
	ocre_oci_signatures_free(&signatures);
}

static int add_key(const char *name)
{
	struct ocre_error error = {0};
	struct bytes text = read_data(name);

	bytes_add(&text, "", 1);

	const int rc = add_keys(&keys, name, (const char *)text.data, &error);

	bytes_free(&text);

	return check_error(rc, &error);
}

static enum ocre_oci_signature_result check(const char *name)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	struct bytes lines = read_data("signatures.txt");

	bytes_add(&lines, "", 1);

	const char *line = strstr((const char *)lines.data, name);

	TEST_ASSERT_NOT_NULL(line);
	line += strlen(name);
	ocre_oci_signatures_free(&signatures);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, line, strcspn(line, "\n")));
	bytes_free(&lines);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_digest_parse(IMAGE, digest));

	return ocre_oci_signatures_check(&signatures, digest, &keys, NULL);
}

static void test_keys(void)
{
	ASSERT_WORKS(add_key(RIGHT_KEY));
	ASSERT_FAILS("'" OTHER_KEY "' is a key of the type ECDSA " OTHER_NAME
		     ", which this Ocre does not accept. Use one of the type " RIGHT_NAME
		     ": openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:" RIGHT_NAME
		     " -pkeyopt ec_param_enc:named_curve -aes256",
		     add_key(OTHER_KEY));
	ASSERT_FAILS("'small.pem' is a key of the type ECDSA P-256, which this Ocre does not accept. Use one of the "
		     "type " RIGHT_NAME ": ",
		     add_key("small.pem"));
	ASSERT_FAILS("'needs.txt' is not a public key of the type ECDSA " RIGHT_NAME, add_key("needs.txt"));
	TEST_ASSERT_EQUAL_size_t(1, keys.count);
}

static void test_signatures(void)
{
	ASSERT_WORKS(add_key(RIGHT_KEY));
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, check(RIGHT_BUNDLE));
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED_BY_OTHERS, check(OTHER_BUNDLE));
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED_BY_OTHERS, check("small key\t"));
}

static void test_other_type(void)
{
	TEST_ASSERT_NOT_EQUAL(0, ocre_platform_ecdsa_get_size(RIGHT_CURVE));
	TEST_ASSERT_EQUAL_size_t(0, ocre_platform_ecdsa_get_size(OTHER_CURVE));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_keys);
	RUN_TEST(test_signatures);
	RUN_TEST(test_other_type);
	return UNITY_END();
}
