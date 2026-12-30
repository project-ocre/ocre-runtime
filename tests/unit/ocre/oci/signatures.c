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
#include <sys/stat.h>

#include <unity.h>
#include <unistd.h>

#include "oci/digest.h"
#include "oci/ecdsa.h"
#include "oci/keys.h"
#include "oci/signature.h"
#include "util/base64.h"
#include "util/rm_rf.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

#define IMAGE "sha256:383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

static char dir[] = "/tmp/ocre-sign-XXXXXX";
static struct bytes lines;
static struct ocre_oci_keys keys;
static struct ocre_oci_signatures signatures;
static uint8_t digest[OCRE_OCI_DIGEST_SIZE];

void setUp(void)
{
	char path[64];

	strcpy(dir + strlen(dir) - 6, "XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(dir));
	snprintf(path, sizeof(path), "%s/trust", dir);
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_digest_parse(IMAGE, digest));
	lines = read_data("signatures.txt");
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_oci_keys_free(&keys);
	ocre_oci_signatures_free(&signatures);
	bytes_free(&lines);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
}

static void write_file(const char *name, const void *data, size_t size)
{
	char path[128];

	snprintf(path, sizeof(path), "%s/%s", dir, name);

	FILE *file = fopen(path, "wb");

	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_EQUAL_size_t(size, fwrite(data, 1, size, file));
	TEST_ASSERT_EQUAL_INT(0, fclose(file));
}

static void copy_key(const char *name, const char *target)
{
	struct bytes key = read_data(name);

	write_file(target, key.data, key.size);
	bytes_free(&key);
}

static int read_keys(void)
{
	struct ocre_error error = {0};

	ocre_oci_keys_free(&keys);

	return check_error(ocre_oci_keys_read(dir, &keys, &error), &error);
}

static bool has_key(const char *name)
{
	char path[128];

	snprintf(path, sizeof(path), "%s/%s", dir, name);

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
	ocre_oci_keys_warn(dir);
	ocre_oci_keys_require(true);
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());

	/* These are no keys: an editor has left the first one */

	write_file("trust/.a.pem", "x", 1);
	write_file("trust/.pem", "x", 1);
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());
	ocre_oci_keys_warn(dir);

	snprintf(path, sizeof(path), "%s/trust", dir);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(path));
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());

	/* A link to nothing */

	TEST_ASSERT_EQUAL_INT(0, symlink("missing", path));
	ASSERT_FAILS("Only signed images are accepted, but there is no key in '", read_keys());
	ocre_oci_keys_require(false);
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_INT(0, remove(path));

	/* If it is not possible to know which keys there are, everything is refused */

	write_file("trust", "x", 1);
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
	write_file("trust/a.pem", all.data, all.size);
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

		write_file(path, "x", 1);
		snprintf(message, sizeof(message), "'%s/%s' is not a public key of the type ECDSA P-256", dir, path);
		ASSERT_FAILS(message, read_keys());
		snprintf(message, sizeof(message), "%s/%s", dir, path);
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
		/* The curve P-384 */
		"-----BEGIN PUBLIC KEY-----\n"
		"MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAEqsdBVVOYVRYN9pLYVYBFvXGkLgsBXTuO\n"
		"mgfVGFZvNMSTGPRbBeGHkFQdMNEJLKr0wXGqFOYpoqr1Lqs8FgCDPKNUFiVOAhKZ\n"
		"-----END PUBLIC KEY-----\n",
		/* The right type, but not a point of the curve */
		"-----BEGIN PUBLIC KEY-----\n"
		"MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEAAAAAAAAAAAAAAAAAAAAAAAAAAAA\n"
		"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA==\n"
		"-----END PUBLIC KEY-----\n",
	};

	/* One mistake is enough, also if another key is right */

	copy_key("trusted.pem", "trust/a.pem");

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		write_file("trust/b.pem", texts[i], strlen(texts[i]));
		ASSERT_FAILS("/trust/b.pem' is not a public key of the type ECDSA P-256", read_keys());
		TEST_ASSERT_EQUAL_size_t(0, keys.count);
	}

	char path[64];

	snprintf(path, sizeof(path), "%s/trust/c.pem", dir);
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
	copy_key("other.pem", "trust/b.pem");
	ASSERT_FAILS("/trust/c.pem' cannot be read: ", read_keys());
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
		{"several signatures", OCRE_OCI_SIGNED},
		{"other key", OCRE_OCI_SIGNED_BY_OTHERS},
		{"other signature", OCRE_OCI_SIGNED_BY_OTHERS},
		{"other type in the signature", OCRE_OCI_SIGNED_BY_OTHERS},
		{"no signature", OCRE_OCI_SIGNED_BY_OTHERS},
		{"too many signatures", OCRE_OCI_SIGNED_BY_OTHERS},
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
	TEST_ASSERT_EQUAL_STRING("/trust/b.pem", name + strlen(dir));

	/* Without the second key, the third one is the best that there is, and then another one is */

	char path[64];

	snprintf(path, sizeof(path), "%s/trust/b.pem", dir);
	TEST_ASSERT_EQUAL_INT(0, remove(path));
	ASSERT_WORKS(read_keys());
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED_BY_OTHERS, ocre_oci_signatures_check(&signatures, digest, &keys, &name));
	add_bundle("right");
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, ocre_oci_signatures_check(&signatures, digest, &keys, &name));
	TEST_ASSERT_EQUAL_STRING("/trust/a.pem", name + strlen(dir));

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
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_read(dir, "trust", &signatures));
	TEST_ASSERT_NULL(signatures.text);

	add_bundle("other key");
	add_bundle("right");

	/* The last zero can be missing, as after a mistake */

	for (int i = 0; i < 2; i++) {
		struct ocre_oci_signatures stored;

		write_file("trust/signature", signatures.text, signatures.size - i);
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_read(dir, "trust", &stored));
		TEST_ASSERT_EQUAL_INT(OCRE_OCI_SIGNED, ocre_oci_signatures_check(&stored, digest, &keys, NULL));
		ocre_oci_signatures_free(&stored);
	}

	ocre_oci_signatures_free(&signatures);
	snprintf(path, sizeof(path), "%s/trust/signature", dir);
	TEST_ASSERT_EQUAL_INT(0, remove(path));
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_signatures_read(dir, "trust", &signatures));
}

/* Every bit counts: the signature is in base64, so change what is below it */
static void test_changed_signature(void)
{
	size_t size;
	char *bundle = find_bundle("right");
	char *start = strstr(bundle, "\"sig\": \"") + strlen("\"sig\": \"");
	const size_t text_size = strcspn(start, "\"");
	uint8_t *data = ocre_util_base64_decode(start, text_size, &size);

	TEST_ASSERT_NOT_NULL(data);
	copy_key("trusted.pem", "trust/a.pem");
	ASSERT_WORKS(read_keys());

	for (size_t i = 0; i < size; i++) {
		for (int bit = 0; bit < 8; bit++) {
			char message[48];

			data[i] ^= 1 << bit;

			char *text = ocre_util_base64_encode(data, size);

			data[i] ^= 1 << bit;
			snprintf(message, sizeof(message), "byte %zu, bit %d", i, bit);
			memcpy(start, text, text_size);
			free(text);
			ocre_oci_signatures_free(&signatures);
			TEST_ASSERT_EQUAL_INT(0, ocre_oci_signatures_add(&signatures, bundle, strlen(bundle)));
			TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_OCI_SIGNED_BY_OTHERS,
						      ocre_oci_signatures_check(&signatures, digest, &keys, NULL),
						      message);
		}
	}

	free(data);
	free(bundle);
}

/* The form of the two numbers. One that is not exact is refused, because then a signature could be written in several
 * ways.
 */
static void test_form_of_signature(void)
{
	static const struct {
		uint8_t size;
		uint8_t data[80];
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
		/* A number with 33 bytes that are not a zero and 32 others */
		{40, {0x30, 0x26, 0x02, 0x21, 0x01, [37] = 0x02, 0x01, 0x01}},
	};

	copy_key("trusted.pem", "trust/a.pem");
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

	for (int i = 1; failed; i++) {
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
	TEST_ASSERT_EQUAL_STRING("There is not enough memory", error.text);
	ocre_error_clear(&error);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_keys);
	RUN_TEST(test_keys);
	RUN_TEST(test_names_of_keys);
	RUN_TEST(test_wrong_keys);
	RUN_TEST(test_results);
	RUN_TEST(test_several);
	RUN_TEST(test_stored);
	RUN_TEST(test_changed_signature);
	RUN_TEST(test_form_of_signature);
	RUN_TEST(test_manifest);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
