/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The trusted keys, and the check of a signature. The files of data/make_signatures.py have the signatures. */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "oci/digest.h"
#include "oci/keys.h"
#include "oci/signature.h"
#include "util/base64.h"
#include "util/rm_rf.h"

#include "fail_alloc.h"
#include "files.h"
#include "oci_fixture.h"

#define IMAGE	  "sha256:383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

#define WRONG_KEY "is not a public key of the type ECDSA P-384 or P-521"

/* A real board needs about a second for each signature, and some tests check hundreds of them. There, they only take
 * some of the steps. Linux and the simulators still take all of them, and the simulators with the same library.
 */
#if defined(OCRE_TEST_BOARD_DIRECTORY) && !defined(CONFIG_ARCH_SIM) && !defined(CONFIG_ARCH_POSIX)
#define IS_SLOW true
#else
#define IS_SLOW false
#endif

static struct bytes lines;
static struct ocre_oci_keys keys;
static struct ocre_oci_signatures signatures;
static uint8_t digest[OCRE_OCI_DIGEST_SIZE];

/* The library for the check can have too little memory too. This is the number of the call that fails, or 0. */
static int failing_call;

static bool library_fails(void)
{
	return failing_call && !--failing_call;
}

enum ocre_platform_ecdsa_result __real_ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve,
								     const uint8_t *key);
enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve,
								     const uint8_t *key);

enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve,
								     const uint8_t *key)
{
	return library_fails() ? OCRE_PLATFORM_ECDSA_NOT_CHECKED : __real_ocre_platform_ecdsa_check_key(curve, key);
}

int __real_ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
				    const void *data, size_t size, uint8_t *hash);
int __wrap_ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
				    const void *data, size_t size, uint8_t *hash);

int __wrap_ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
				    const void *data, size_t size, uint8_t *hash)
{
	return library_fails() ? -1 : __real_ocre_platform_ecdsa_hash(curve, start, start_size, data, size, hash);
}

enum ocre_platform_ecdsa_result __real_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);
enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);

enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash)
{
	return library_fails() ? OCRE_PLATFORM_ECDSA_NOT_CHECKED
			       : __real_ocre_platform_ecdsa_verify(curve, key, signature, hash);
}

void setUp(void)
{
	tmp_dir_create();
	tmp_mkdir("trust");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_digest_parse(IMAGE, digest));
	lines = read_data("signatures.txt");
}

void tearDown(void)
{
	fail_alloc_stop();
	failing_call = 0;
	ocre_oci_keys_free(&keys);
	ocre_oci_signatures_free(&signatures);
	bytes_free(&lines);
	tmp_dir_remove();
}

static void copy_key(const char *name, const char *target)
{
	struct bytes key = read_data(name);

	tmp_write(target, key.data, key.size);
	bytes_free(&key);
}

static int read_keys(void)
{
	struct ocre_error error = {0};

	ocre_oci_keys_free(&keys);

	return check_error(ocre_oci_keys_read(tmp_dir, &keys, &error), &error);
}

static bool has_key(const char *name)
{
	char path[128];

	snprintf(path, sizeof(path), "%s/%s", tmp_dir, name);

	for (size_t i = 0; i < keys.count; i++) {
		if (!strcmp(keys.keys[i].name, path)) {
			return true;
		}
	}

	return false;
}

/* Keys */

static void test_no_keys(void)
{
	char path[64];

	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_size_t(0, keys.count);
	ocre_oci_keys_warn(tmp_dir);
	ocre_oci_keys_require(true);
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());

	/* These are no keys: an editor has left the first one */

	tmp_write("trust/.a.pem", "x", 1);
	tmp_write("trust/.pem", "x", 1);
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());
	ocre_oci_keys_warn(tmp_dir);

	snprintf(path, sizeof(path), "%s/trust", tmp_dir);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(path));
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());

	/* A link to nothing */

	if (tmp_symlink("missing", "trust")) {
		ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());
		ocre_oci_keys_require(false);
		ASSERT_WORKS(read_keys());
		TEST_ASSERT_EQUAL_INT(0, remove(path));
	}

	ocre_oci_keys_require(false);

	/* If it is not possible to know which keys there are, everything is refused */

	tmp_write("trust", "x", 1);
	ASSERT_FAILS("cannot be read: Not a directory", read_keys());
}

static void test_keys(void)
{
	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_size_t(2, keys.count);
	TEST_ASSERT_TRUE(has_key("trust/a.pem"));
	TEST_ASSERT_TRUE(has_key("trust/b.pem"));
	TEST_ASSERT_NOT_EQUAL(0, memcmp(keys.keys[0].point, keys.keys[1].point, sizeof(keys.keys[0].point)));

	/* One file with both, with text around them and the ends of lines of Windows */

	struct bytes all = {0};
	struct bytes one = read_data("trusted.pem");
	struct bytes other = read_data("other.pem");

	bytes_add_text(&all, "The key of the company:\r\n");

	for (size_t i = 0; i < one.size; i++) {
		bytes_add(&all, one.data[i] == '\n' ? "\r\n" : (const char *)&one.data[i], one.data[i] == '\n' ? 2 : 1);
	}

	bytes_add_text(&all, "And the old one:\n");
	bytes_add(&all, other.data, other.size);
	tmp_write("trust/a.pem", all.data, all.size);
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_size_t(3, keys.count);
	bytes_free(&all);
	bytes_free(&one);
	bytes_free(&other);
}

/* A name that is not the usual one must not mean that everything is accepted. cosign writes a cosign.pub. */
static void test_names_of_keys(void)
{
	static const char *const names[] = {"cosign.pub", "A.PEM", "key", "a.pem~"};
	char path[64];
	char message[256];

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		snprintf(path, sizeof(path), "trust/%s", names[i]);
		copy_key("trusted.pem", path);
		ASSERT_WORKS(read_keys());
		TEST_ASSERT_EQUAL_size_t_MESSAGE(1, keys.count, names[i]);
		TEST_ASSERT_TRUE_MESSAGE(has_key(path), names[i]);

		tmp_write(path, "x", 1);
		snprintf(message, sizeof(message), "'%s/%s' " WRONG_KEY, tmp_dir, path);
		ASSERT_FAILS(message, read_keys());
		snprintf(message, sizeof(message), "%s/%s", tmp_dir, path);
		TEST_ASSERT_EQUAL_INT(0, remove(message));
	}
}

static void test_wrong_keys(void)
{
	static const char *const texts[] = {
		"",
		"x",
		"-----BEGIN PUBLIC KEY-----\n-----END PUBLIC KEY-----\n",
		"-----BEGIN PUBLIC KEY-----\n",
		"-----BEGIN PUBLIC KEY-----\nMFkw\n-----END PUBLIC KEY-----\n",
		"-----BEGIN PUBLIC KEY-----\nMFk?\n-----END PUBLIC KEY-----\n",
		"-----BEGIN EC PRIVATE KEY-----\nMFkw\n-----END EC PRIVATE KEY-----\n",
#define KEY(text) "-----BEGIN PUBLIC KEY-----\n" text "\n-----END PUBLIC KEY-----\n"
		/* Ed25519, and the curves secp256k1 and brainpoolP384r1 */
		KEY("MCowBQYDK2VwAyEA86OS7iBRdVsDALoi81kLDk7biHvDH6SxgLr6hG2qCyI="),
		KEY("MFYwEAYHKoZIzj0CAQYFK4EEAAoDQgAEOpoC3n29bRhH/aL414fLd2im9BmrpnSB5E30a/m9hpdSo6bMlU9tRcS1EiL1HxuU"
		    "VYgU3smiXcXgflylvEye+Q=="),
		KEY("MHowFAYHKoZIzj0CAQYJKyQDAwIIAQELA2IABBsAh0a/dvFIYgHtlMNhzXPMVbSG1DTDXpZoQj2O52Z10nIseiSZ4FZaISAC"
		    "Hd+9OEvjwx3FTpA2MjRowyZU0Vm1QyPRI8OV1/hkcZ+2pFifTKgMSibck/N4EaZvmJrzDQ=="),
		/* P-384 with only the number X */
		KEY("MEYwEAYHKoZIzj0CAQYFK4EEACIDMgADaO19+11g/GrDgJlBwYbtySlp0u1KKXPNTIyeaZ7HxND3BCt7oa1ZXp1JO9giB2Bf"),
	/* The keys of the tests, with only zeros as the point, with one more byte, and with one less */
#define START_384 "MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAE"
#define POINT_384                                                                                                      \
	"wleEGAy4dh5EBgS4yLx5pTEdlLSQgcvWrU76PsFSHTSGM0jJmaguL0wlqXpyZzRQiamXf7Zb0X8MDiKsC0pKmew3HTuN9s/SfbCKJ4RFTSxU" \
	"gR9TQT/eONDdx3B8oc"
		KEY(START_384 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
			      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"),
		KEY(START_384 POINT_384 "aeAA=="),
		KEY(START_384 POINT_384 "Y="),
#define START_521 "MIGbMBAGByqGSM49AgEGBSuBBAAjA4GGAAQA"
#define POINT_521                                                                                                      \
	"gvnxC1GT1z+2qSjIVezdcCUsTcgVGnlxkhabRoF4odThCqg0GMClxUp8iZ/uFEc3UsPGvyytIcvuuazqyofd3N0A5ZlKdsMiMPv1QdcUswlK" \
	"3d8lmMRtNm3u8J/Bss5QmG+Pin2Vg/Z3H6LerTHt7DJkq/wTr2GnVGkq9r7Mn1Uz3"
		KEY(START_521 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
			      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="),
		KEY(START_521 POINT_521 "/YA"),
		KEY(START_521 POINT_521 "w=="),
	};

	/* One mistake is enough, also if another key is right */

	copy_key("trusted.pem", "trust/a.pem");

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		tmp_write("trust/b.pem", texts[i], strlen(texts[i]));
		ASSERT_FAILS("/trust/b.pem' " WRONG_KEY, read_keys());
		TEST_ASSERT_EQUAL_size_t(0, keys.count);
	}

	tmp_mkdir("trust/c.pem");
	copy_key("other.pem", "trust/b.pem");
	ASSERT_FAILS("/trust/c.pem' cannot be read: ", read_keys());
}

/* cosign makes keys of this type, so the message tells what to do */
static void test_small_key(void)
{
	copy_key("trusted.pem", "trust/a.pem");
	copy_key("small.pem", "trust/b.pem");
	ASSERT_FAILS("/trust/b.pem' is a key of the type ECDSA P-256, which this Ocre does not accept. Use one of the "
		     "type P-384 or P-521: openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-384 "
		     "-pkeyopt ec_param_enc:named_curve -aes256 -out release.key",
		     read_keys());
	TEST_ASSERT_EQUAL_size_t(0, keys.count);
}

/* Signatures */

/* Returns the bundle with a name, which ends with a zero */
static char *find_bundle(const char *name)
{
	char start[64];
	const char *text = (const char *)lines.data;
	const char *end = text + lines.size;

	snprintf(start, sizeof(start), "%s\t", name);

	while (text < end) {
		const char *next = memchr(text, '\n', (size_t)(end - text));

		TEST_ASSERT_NOT_NULL(next);

		if (!strncmp(text, start, strlen(start))) {
			text += strlen(start);

			return strndup(text, (size_t)(next - text));
		}

		text = next + 1;
	}

	TEST_FAIL_MESSAGE(name);

	return NULL;
}

static void add_bundle(const char *name)
{
	char *bundle = find_bundle(name);

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, bundle, strlen(bundle)));
	free(bundle);
}

static enum ocre_oci_signature_result check(const char *name)
{
	ocre_oci_signatures_free(&signatures);
	add_bundle(name);

	return ocre_oci_signatures_check(&signatures, digest, &keys, NULL);
}

static void test_results(void)
{
	static const struct {
		const char *name;
		enum ocre_oci_signature_result result;
	} tests[] = {
		{"right", OCRE_OCI_SIGNED},
		{"several subjects", OCRE_OCI_SIGNED},
		{"other key", OCRE_OCI_SIGNED_BY_OTHERS},
		{"small key", OCRE_OCI_SIGNED_BY_OTHERS},
		{"other signature", OCRE_OCI_SIGNED_BY_OTHERS},
		{"other type in the signature", OCRE_OCI_SIGNED_BY_OTHERS},
		{"hash of a small key", OCRE_OCI_SIGNED_BY_OTHERS},
		{"hash of a large key", OCRE_OCI_SIGNED_BY_OTHERS},
		{"no signature", OCRE_OCI_NOT_SIGNED},
		{"several signatures", OCRE_OCI_NOT_SIGNED},
		{"other things and a signature", OCRE_OCI_NOT_SIGNED},
		{"other image", OCRE_OCI_NOT_SIGNED},
		{"other hash", OCRE_OCI_NOT_SIGNED},
		{"no subject", OCRE_OCI_NOT_SIGNED},
		{"attestation", OCRE_OCI_NOT_SIGNED},
		{"other statement", OCRE_OCI_NOT_SIGNED},
		{"other payload", OCRE_OCI_NOT_SIGNED},
		{"no JSON", OCRE_OCI_NOT_SIGNED},
		{"no base64", OCRE_OCI_NOT_SIGNED},
		{"no envelope", OCRE_OCI_NOT_SIGNED},
	};
	size_t count = 0;

	copy_key("trusted.pem", "trust/a.pem");
	ASSERT_WORKS(read_keys());

	for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(tests[i].result, check(tests[i].name), tests[i].name);
	}

	/* None of them is forgotten */

	for (size_t i = 0; i < lines.size; i++) {
		count += lines.data[i] == '\n';
	}

	TEST_ASSERT_EQUAL_size_t(count, sizeof(tests) / sizeof(tests[0]));
}

static void test_several(void)
{
	const char *name;

	TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, NULL));
	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, NULL));
	add_bundle("no envelope");
	add_bundle("other image");
	add_bundle("other key");
	TEST_ASSERT_EQUAL_size_t(3, signatures.count);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, &name));
	TEST_ASSERT_EQUAL_STRING("/trust/b.pem", name + strlen(tmp_dir));

	/* Without the second key, the third one is the best that there is, and then another one is */

	char path[64];

	snprintf(path, sizeof(path), "%s/trust/b.pem", tmp_dir);
	TEST_ASSERT_EQUAL_INT(0, remove(path));
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED_BY_OTHERS, ocre_oci_signatures_check(&signatures, digest, &keys, &name));
	add_bundle("right");
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, &name));
	TEST_ASSERT_EQUAL_STRING("/trust/a.pem", name + strlen(tmp_dir));

	/* The same one again changes nothing, and neither does something that is not text */

	add_bundle("right");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, "{\0}", 3));
	TEST_ASSERT_EQUAL_size_t(4, signatures.count);

	/* Another image has the same signatures */

	digest[0] ^= 1;
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, NULL));
}

static void test_stored(void)
{
	char path[64];

	copy_key("trusted.pem", "trust/a.pem");
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_read(tmp_dir, "trust", &signatures));
	TEST_ASSERT_NULL(signatures.text);

	add_bundle("other key");
	add_bundle("right");

	/* The last zero can be missing, as after a mistake */

	for (int i = 0; i < 2; i++) {
		struct ocre_oci_signatures stored;

		tmp_write("trust/signature", signatures.text, signatures.size - i);
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_read(tmp_dir, "trust", &stored));
		TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, ocre_oci_signatures_check(&stored, digest, &keys, NULL));
		ocre_oci_signatures_free(&stored);
	}

	ocre_oci_signatures_free(&signatures);
	snprintf(path, sizeof(path), "%s/trust/signature", tmp_dir);
	TEST_ASSERT_EQUAL_INT(0, remove(path));
	tmp_mkdir("trust/signature");
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_signatures_read(tmp_dir, "trust", &signatures));
}

/* The next byte to change. In the two numbers of a signature, a slow board only takes every fifth one. With 5, each of
 * the 8 bits still gets its turn. The type and the size of both numbers, and what is before them, are always there.
 */
static size_t next_byte(const uint8_t *data, size_t i)
{
	/* A size of 128 or more needs one byte more */

	const size_t first = data[1] & 0x80 ? 5 : 4;
	const size_t second = first + data[first - 1];

	if (!IS_SLOW || i < first || (i >= second && i < second + 2)) {
		return i + 1;
	}

	return i < second && i + 5 > second ? second : i + 5;
}

/* Every byte counts: the signature is in base64, so change what is below it. Only one bit of each, to save time. */
static void check_changed_signature(const char *name)
{
	size_t size;
	char *bundle = find_bundle(name);
	char *start = strstr(bundle, "\"sig\": \"") + strlen("\"sig\": \"");
	const size_t text_size = strcspn(start, "\"");
	uint8_t *data = ocre_util_base64_decode(start, text_size, &size);

	TEST_ASSERT_NOT_NULL(data);

	for (size_t i = 0; i < size; i = next_byte(data, i)) {
		char message[32];

		data[i] ^= 1 << i % 8;

		char *text = ocre_util_base64_encode(data, size);

		data[i] ^= 1 << i % 8;
		snprintf(message, sizeof(message), "byte %zu", i);
		memcpy(start, text, text_size);
		free(text);
		ocre_oci_signatures_free(&signatures);
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, bundle, strlen(bundle)));
		TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_OCI_SIGNED_BY_OTHERS,
					      ocre_oci_signatures_check(&signatures, digest, &keys, NULL), message);
	}

	free(data);
	free(bundle);
}

static void test_changed_signature(void)
{
	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");
	ASSERT_WORKS(read_keys());
	check_changed_signature("right");
	check_changed_signature("other key");
}

/* The form of the two numbers. One that is not exact is refused, because then a signature could be written in several
 * ways.
 */
static void test_form_of_signature(void)
{
	static const struct {
		uint8_t size;
		uint8_t data[140];
	} forms[] = {
		{0, {0}},
		{1, {0x30}},
		{2, {0x30, 0x00}},
		{5, {0x30, 0x03, 0x02, 0x01, 0x01}},
		{8, {0x31, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01}},
		{8, {0x30, 0x05, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01}},
		{9, {0x30, 0x07, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01, 0x00}},
		{7, {0x30, 0x05, 0x02, 0x00, 0x02, 0x01, 0x01}},
		{8, {0x30, 0x06, 0x02, 0x01, 0x81, 0x02, 0x01, 0x01}},
		{9, {0x30, 0x07, 0x02, 0x02, 0x00, 0x01, 0x02, 0x01, 0x01}},
		{8, {0x30, 0x06, 0x02, 0x7f, 0x01, 0x02, 0x01, 0x01}},
		{8, {0x30, 0x06, 0x02, 0x01, 0x01, 0x02, 0x02, 0x01}},
		{8, {0x30, 0x06, 0x02, 0x01, 0x00, 0x02, 0x01, 0x01}},
		{8, {0x30, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01}},
		/* Numbers with 32, 48, 49, 66 and 67 bytes */
		{39, {0x30, 0x25, 0x02, 0x20, 0x01, [36] = 0x02, 0x01, 0x01}},
		{55, {0x30, 0x35, 0x02, 0x30, 0x01, [52] = 0x02, 0x01, 0x01}},
		{56, {0x30, 0x36, 0x02, 0x31, 0x01, [53] = 0x02, 0x01, 0x01}},
		{73, {0x30, 0x47, 0x02, 0x42, 0x01, [70] = 0x02, 0x01, 0x01}},
		{74, {0x30, 0x48, 0x02, 0x43, 0x01, [71] = 0x02, 0x01, 0x01}},
		/* The long form of the size: right, for a short one, in two bytes, and cut off */
		{139, {0x30, 0x81, 0x88, 0x02, 0x42, 0x01, [71] = 0x02, 0x42, 0x01}},
		{9, {0x30, 0x81, 0x06, 0x02, 0x01, 0x01, 0x02, 0x01, 0x01}},
		{140, {0x30, 0x82, 0x00, 0x88, 0x02, 0x42, 0x01, [72] = 0x02, 0x42, 0x01}},
		{3, {0x30, 0x81, 0x88}},
		{2, {0x30, 0x81}},
	};

	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");
	ASSERT_WORKS(read_keys());

	for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
		char message[16];
		char *right = find_bundle("right");
		char *start = strstr(right, "\"sig\": \"");
		char *text = ocre_util_base64_encode(forms[i].data, forms[i].size);
		char *bundle = NULL;

		*start = '\0';
		TEST_ASSERT_GREATER_THAN_INT(0, asprintf(&bundle, "%s\"sig\":\"%s\"}]}}", right, text));
		snprintf(message, sizeof(message), "form %zu", i);
		ocre_oci_signatures_free(&signatures);
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, bundle, strlen(bundle)));
		TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_OCI_SIGNED_BY_OTHERS,
					      ocre_oci_signatures_check(&signatures, digest, &keys, NULL), message);
		free(bundle);
		free(text);
		free(right);
	}
}

/* Its manifest */

#define SUBJECT "\"subject\":{\"digest\":\"" IMAGE "\"}"
#define BUNDLE	"{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"digest\":\"" IMAGE "\",\"size\":600}"

static void test_manifest(void)
{
	static const char *const wrong[] = {
		"",
		"[]",
		"{}",
		"{" SUBJECT "}",
		"{\"layers\":[" BUNDLE "]}",
		"{\"subject\":5,\"layers\":[" BUNDLE "]}",
		"{\"subject\":{},\"layers\":[" BUNDLE "]}",
		"{\"subject\":{\"digest\":\"sha256:1\"},\"layers\":[" BUNDLE "]}",
		"{" SUBJECT ",\"layers\":[]}",
		"{" SUBJECT ",\"layers\":[5]}",
		"{" SUBJECT ",\"layers\":{}}",
		"{" SUBJECT ",\"layers\":[{\"mediaType\":\"text/plain\",\"digest\":\"" IMAGE "\",\"size\":6}]}",
		"{" SUBJECT ",\"layers\":[{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"size\":6}]}",
		"{" SUBJECT ",\"layers\":[{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"digest\":\"" IMAGE "\"}]}",
		"{" SUBJECT ",\"layers\":[{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"digest\":\"" IMAGE
		"\",\"size\":-1}]}",
		"{" SUBJECT ",\"layers\":[{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"digest\":\"" IMAGE
		"\",\"size\":8193}]}",
	};
	static const char right[] = "{" SUBJECT ",\"layers\":[" BUNDLE "]}";
	struct ocre_oci_descriptor bundle;
	uint8_t subject[OCRE_OCI_DIGEST_SIZE];

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signature_parse(right, strlen(right), subject, &bundle));
	TEST_ASSERT_EQUAL_MEMORY(digest, subject, sizeof(subject));
	TEST_ASSERT_EQUAL_MEMORY(digest, bundle.digest, sizeof(subject));
	TEST_ASSERT_EQUAL_UINT64(600, bundle.size);

	for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(
			-1, ocre_oci_signature_parse(wrong[i], strlen(wrong[i]), subject, &bundle), wrong[i]);
	}
}

/* Without memory, an image is never accepted, and it is never called unsigned */
static void test_no_memory(void)
{
	bool failed = true;

	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);

		const int rc = read_keys();

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_EQUAL_size_t(failed ? 0 : 2, keys.count);
	}

	add_bundle("right");
	failed = true;

	/* The library needs many allocations. A real board tests the first ones, and then fewer and fewer of them. */

	for (int i = 1; failed; i += IS_SLOW ? 1 + i / 16 : 1) {
		fail_alloc_start(i);

		const enum ocre_oci_signature_result result =
			ocre_oci_signatures_check(&signatures, digest, &keys, NULL);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? OCRE_OCI_NOT_CHECKED : OCRE_OCI_SIGNED, result);
	}

	fail_alloc_start(1);

	const int rc = ocre_oci_signatures_add(&signatures, "{}", 2);

	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL_INT(-1, rc);
	TEST_ASSERT_EQUAL_size_t(1, signatures.count);

	/* The message says it too */

	struct ocre_error error = {0};

	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_signature_explain(OCRE_OCI_NOT_CHECKED, &error));
	TEST_ASSERT_EQUAL_STRING("The signature cannot be checked. Probably there is not enough memory", error.text);
	ocre_error_clear(&error);
}

/* The same if only the library has too little, or fails for another reason */
static void test_library_fails(void)
{
	copy_key("trusted.pem", "trust/a.pem");
	copy_key("other.pem", "trust/b.pem");

	for (int i = 1; i <= 2; i++) {
		failing_call = i;
		ASSERT_FAILS(".pem' cannot be checked. Probably there is not enough memory", read_keys());
		TEST_ASSERT_EQUAL_INT(0, failing_call);
		TEST_ASSERT_EQUAL_size_t(0, keys.count);
	}

	/* The first call makes the hash, and the second one checks the signature. It is also not known if a signature
	 * is from somebody else.
	 */

	ASSERT_WORKS(read_keys());

	for (int i = 1; i <= 2; i++) {
		failing_call = i;
		TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_CHECKED, check("right"));
		TEST_ASSERT_EQUAL_INT(0, failing_call);
		failing_call = i;
		TEST_ASSERT_EQUAL_INT(OCRE_OCI_NOT_CHECKED, check("other signature"));
		TEST_ASSERT_EQUAL_INT(0, failing_call);
	}

	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, check("right"));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_keys);
	RUN_TEST(test_keys);
	RUN_TEST(test_names_of_keys);
	RUN_TEST(test_wrong_keys);
	RUN_TEST(test_small_key);
	RUN_TEST(test_results);
	RUN_TEST(test_several);
	RUN_TEST(test_stored);
	RUN_TEST(test_changed_signature);
	RUN_TEST(test_form_of_signature);
	RUN_TEST(test_manifest);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_library_fails);
	return UNITY_END();
}
