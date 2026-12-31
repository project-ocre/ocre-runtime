/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_SIGNATURES_H
#define OCRE_TEST_SIGNATURES_H

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include <ocre/platform/ecdsa.h>

/* The hashes, the keys and the signatures alone, without images. Each system has another library for them, so the unit
 * tests and the system tests both run this. Most signatures are from Project Wycheproof, which collects the ones that
 * other programs have checked in a wrong way.
 */

/* A firmware can have only one of the types. Then the tests are for this one. */
static bool test_has(enum ocre_platform_ecdsa_curve curve)
{
	return ocre_platform_ecdsa_get_size(curve) != 0;
}

/* Also test the functions that are only in this file. The program has the file already, so the others need new names.
 */

#define ocre_oci_signature_parse   test_signature_parse
#define ocre_oci_signatures_add	   test_signatures_add
#define ocre_oci_signatures_read   test_signatures_read
#define ocre_oci_signatures_free   test_signatures_free
#define ocre_oci_signatures_check  test_signatures_check
#define ocre_oci_signature_explain test_signature_explain

#include "../../src/ocre/oci/signature.c"

#undef ocre_oci_signature_parse
#undef ocre_oci_signatures_add
#undef ocre_oci_signatures_read
#undef ocre_oci_signatures_free
#undef ocre_oci_signatures_check
#undef ocre_oci_signature_explain

struct test_bytes {
	uint8_t data[4400]; /* One signature is so long */
	size_t size;
};

/* Bytes in hexadecimal digits, until the end or a space. "-" is nothing. Returns what follows. */
static const char *test_from_hex(const char *text, struct test_bytes *bytes)
{
	bytes->size = 0;

	for (; *text && *text != ' ' && *text != '-'; text += 2) {
		const char digits[] = {text[0], text[1], '\0'};

		TEST_ASSERT_LESS_THAN_size_t(sizeof(bytes->data), bytes->size);
		bytes->data[bytes->size++] = (uint8_t)strtoul(digits, NULL, 16);
	}

	return strchr(text, ' ') ? strchr(text, ' ') + 1 : "";
}

/* Hashes */

static void test_check_hash(enum ocre_platform_ecdsa_curve curve, const char *text, size_t size, size_t first,
			    const char *expected)
{
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];
	static struct test_bytes right;

	test_from_hex(expected, &right);
	TEST_ASSERT_EQUAL_size_t(right.size, ocre_platform_ecdsa_get_hash_size(curve));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_ecdsa_hash(curve, text, first, text + first, size - first, hash));
	TEST_ASSERT_EQUAL_MEMORY(right.data, hash, right.size);
}

/* An example of NIST, and a longer text in two parts */
static void test_signature_hashes(void)
{
	static const char *const abc[] = {
		"cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7",
		"ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd"
		"454d4423643ce80e2a9ac94fa54ca49f",
	};
	static const char *const thousand[] = {
		"f54480689c6b0b11d0303285d9a81b21a93bca6ba5a1b4472765dca4da45ee328082d469c650cd3b61b16d3266ab8ced",
		"67ba5535a46e3f86dbfbed8cbbaf0125c76ed549ff8b0b9e03e0c88cf90fa634fa7b12b47d77b694de488ace8d9a6596"
		"7dc96df599727d3292a8d9d447709c97",
	};
	static const size_t parts[] = {0, 1, 111, 112, 128, 999, 1000};
	static char text[1000];

	memset(text, 'a', sizeof(text));

	for (int curve = OCRE_PLATFORM_ECDSA_P384; curve <= OCRE_PLATFORM_ECDSA_P521; curve++) {
		if (!test_has(curve)) {
			continue;
		}

		test_check_hash(curve, "abc", 3, 1, abc[curve]);

		for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
			test_check_hash(curve, text, sizeof(text), parts[i], thousand[curve]);
		}
	}
}

/* Keys */

static void test_signature_keys(void)
{
	/* X is 0. In the second one, it is the prime number of the curve, which would be the same point. With P-521,
	 * this is also possible for Y: 521 bits need 66 bytes, so there is room for a larger number.
	 */

	static const struct {
		enum ocre_platform_ecdsa_result result;
		enum ocre_platform_ecdsa_curve curve;
		const char *text;
	} keys[] = {
#define P384	OCRE_PLATFORM_ECDSA_P384
#define P521	OCRE_PLATFORM_ECDSA_P521
#define RIGHT	OCRE_PLATFORM_ECDSA_RIGHT
#define WRONG	OCRE_PLATFORM_ECDSA_WRONG
#define ZERO_48 "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
#define Y_384	"c306610fb0ae5a159cf45c06069f22a6c5eb3641c602d42dea2c4b4f75550793406d80d2b91ad54f9048bd487af1ade1"
#define P_384	"fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff"
		{RIGHT, P384, "04" ZERO_48 Y_384},
		{WRONG, P384, "04" P_384 Y_384},
		{WRONG, P384, "00" ZERO_48 Y_384},
		{WRONG, P384, "02" ZERO_48 Y_384},
		{WRONG, P384, "06" ZERO_48 Y_384},
		{WRONG, P384, "07" ZERO_48 Y_384},
		{WRONG, P384, "04" Y_384 ZERO_48},
		/* The point at infinity, in the two ways that somebody could write it */
		{WRONG, P384, "04" ZERO_48 ZERO_48},
		{WRONG, P384, "00" ZERO_48 ZERO_48},
#define ZERO_66 ZERO_48 "000000000000000000000000000000000000"
#define Y_521                                                                                                          \
	"012df13601594a883ef2d935e44bb90bf4d6619b74e52af7552f97769011c0719eb439cfab2a88d40fe59a2bed1f43557169a2d0a2cc" \
	"d280c607b92bbf51ffe0b078"
#define P_521                                                                                                          \
	"01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff" \
	"ffffffffffffffffffffffff"
		{RIGHT, P521, "04" ZERO_66 Y_521},
		{WRONG, P521, "04" P_521 Y_521},
		{WRONG, P521,
		 "04" ZERO_66 "032df13601594a883ef2d935e44bb90bf4d6619b74e52af7552f97769011c0719eb439cfab2a88d40fe59a2b"
		 "ed1f43557169a2d0a2ccd280c607b92bbf51ffe0b077"},
		{WRONG, P521, "00" ZERO_66 Y_521},
		{WRONG, P521, "03" ZERO_66 Y_521},
		{WRONG, P521, "04" Y_521 ZERO_66},
		{WRONG, P521, "04" ZERO_66 ZERO_66},
		{WRONG, P521, "00" ZERO_66 ZERO_66},
#undef P384
#undef P521
#undef RIGHT
#undef WRONG
	};
	/* The hash and both numbers do not matter */
	static const uint8_t data[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE] = {[47] = 1, [65] = 1, [95] = 1, [131] = 1};
	static struct test_bytes key;

	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (!test_has(keys[i].curve)) {
			continue;
		}

		test_from_hex(keys[i].text, &key);
		TEST_ASSERT_EQUAL_size_t(1 + 2 * ocre_platform_ecdsa_get_size(keys[i].curve), key.size);
		TEST_ASSERT_EQUAL_INT_MESSAGE(keys[i].result, ocre_platform_ecdsa_check_key(keys[i].curve, key.data),
					      keys[i].text);
		TEST_ASSERT_NOT_EQUAL(OCRE_PLATFORM_ECDSA_RIGHT,
				      ocre_platform_ecdsa_verify(keys[i].curve, key.data, data, data));
	}
}

/* Signatures */

/* What the numbers get if the curve is the one of the key, and not the one that their size tells */
static bool test_fill(const struct number *number, size_t size, uint8_t *data)
{
	if (number->size > size) {
		return false;
	}

	memset(data, 0, size - number->size);
	memcpy(data + size - number->size, number->data, number->size);

	return true;
}

static bool test_is_right(enum ocre_platform_ecdsa_curve curve, const uint8_t *key, const struct test_bytes *message,
			  const struct test_bytes *signature, int *small, const char *line)
{
	struct number r;
	struct number s;
	enum ocre_platform_ecdsa_curve found;
	uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t others[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];
	const size_t size = ocre_platform_ecdsa_get_size(curve);

	if (!read_numbers(signature->data, signature->size, &r, &s) || !test_fill(&r, size, numbers) ||
	    !test_fill(&s, size, numbers + size)) {
		return false;
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_ecdsa_hash(curve, message->data, message->size, "", 0, hash));

	const enum ocre_platform_ecdsa_result result = ocre_platform_ecdsa_verify(curve, key, numbers, hash);

	TEST_ASSERT_NOT_EQUAL_MESSAGE(OCRE_PLATFORM_ECDSA_NOT_CHECKED, result, line);

	if (result != OCRE_PLATFORM_ECDSA_RIGHT) {
		return false;
	}

	/* The size tells the right curve, except for a few here: they are for keys that were made for a small number */

	if (find_curve(&r, &s, &found, others) && found == curve) {
		TEST_ASSERT_EQUAL_MEMORY(numbers, others, 2 * size);
	} else {
		(*small)++;
	}

	return true;
}

static void test_wycheproof(enum ocre_platform_ecdsa_curve curve, const char *const *lines, size_t count, int valid,
			    int invalid, int small)
{
	static struct test_bytes key;
	static struct test_bytes message;
	static struct test_bytes signature;
	int counts[2] = {0};
	int found_small = 0;

	if (!test_has(curve)) {
		TEST_IGNORE_MESSAGE("This build does not have the type");
	}

	for (size_t i = 0; i < count; i++) {
		const char *text = strchr(lines[i], ' ') + 1;

		if (!strncmp(lines[i], "key ", 4)) {
			test_from_hex(text, &key);
			TEST_ASSERT_EQUAL_size_t(1 + 2 * ocre_platform_ecdsa_get_size(curve), key.size);
			TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_PLATFORM_ECDSA_RIGHT,
						      ocre_platform_ecdsa_check_key(curve, key.data), text);
			continue;
		}

		const bool is_valid = *lines[i] == 'v';

		text = test_from_hex(strchr(text, ' ') + 1, &message);
		test_from_hex(text, &signature);
		TEST_ASSERT_EQUAL_INT_MESSAGE(
			is_valid, test_is_right(curve, key.data, &message, &signature, &found_small, lines[i]),
			lines[i]);
		counts[is_valid]++;
	}

	TEST_ASSERT_EQUAL_INT(valid, counts[true]);
	TEST_ASSERT_EQUAL_INT(invalid, counts[false]);
	TEST_ASSERT_EQUAL_INT(small, found_small);
}

static void test_wycheproof_p384(void)
{
	static const char *const lines[] = {
#include "wycheproof/p384.inc"
	};

	test_wycheproof(OCRE_PLATFORM_ECDSA_P384, lines, sizeof(lines) / sizeof(lines[0]), 194, 310, 10);
}

static void test_wycheproof_p521(void)
{
	static const char *const lines[] = {
#include "wycheproof/p521.inc"
	};

	test_wycheproof(OCRE_PLATFORM_ECDSA_P521, lines, sizeof(lines) / sizeof(lines[0]), 232, 310, 10);
}

/* A number that is 0, or not below the order of the curve. Our own code only refuses some of them before the library.
 * The key is the point of the curve that all the others are made from.
 */
static void test_signature_numbers(void)
{
#define G_384                                                                                                          \
	"aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7"             \
	"3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f"
#define N_384 "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973"
#define X_521                                                                                                          \
	"00c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ff"             \
	"a8de3348b3c1856a429bf97e7e31c2e5bd66"
#define Y_G_521                                                                                                        \
	"011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad"             \
	"0761353c7086a272c24088be94769fd16650"
#define N_521                                                                                                          \
	"01fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffa51868783bf2f966b7fcc0148f709"             \
	"a5d03bb5c9b8899c47aebb6fb71e91386409"
	static const char *const keys[] = {"04" G_384, "04" X_521 Y_G_521};
	static const char *const orders[] = {N_384, N_521};
	static struct test_bytes key;
	static struct test_bytes order;
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];
	uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];

	for (int curve = OCRE_PLATFORM_ECDSA_P384; curve <= OCRE_PLATFORM_ECDSA_P521; curve++) {
		if (!test_has(curve)) {
			continue;
		}

		const size_t size = ocre_platform_ecdsa_get_size(curve);

		test_from_hex(keys[curve], &key);
		test_from_hex(orders[curve], &order);

		/* With a hash of 0 and r = s, the point of the check is the key itself. So r has to be its X. */

		memset(hash, 0, sizeof(hash));
		memcpy(numbers, key.data + 1, size);
		memcpy(numbers + size, key.data + 1, size);
		TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_ECDSA_RIGHT,
				      ocre_platform_ecdsa_verify(curve, key.data, numbers, hash));

		/* Which number is wrong, and how: 0, the order, or as large as the bytes can be */

		for (int i = 0; i < 6; i++) {
			uint8_t *number = numbers + i % 2 * size;

			if (i < 2) {
				memset(number, 0, size);
			} else if (i < 4) {
				memcpy(number, order.data, size);
			} else {
				memset(number, 0xff, size);
			}

			TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_ECDSA_WRONG,
					      ocre_platform_ecdsa_verify(curve, key.data, numbers, hash));
			memcpy(number, key.data + 1, size);
		}

		/* Each byte of the hash counts */

		for (size_t i = 0; i < ocre_platform_ecdsa_get_hash_size(curve); i += 7) {
			hash[i] = 1;
			TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_ECDSA_WRONG,
					      ocre_platform_ecdsa_verify(curve, key.data, numbers, hash));
			hash[i] = 0;
		}
	}
}

/* The size of the larger number tells the curve */
static void test_signature_curves(void)
{
	static const struct {
		size_t r;
		size_t s;
		int curve; /* -1 for none */
	} tests[] = {
		{1, 1, -1},
		{32, 32, -1},
		{33, 1, OCRE_PLATFORM_ECDSA_P384},
		{1, 33, OCRE_PLATFORM_ECDSA_P384},
		{48, 48, OCRE_PLATFORM_ECDSA_P384},
		{49, 48, OCRE_PLATFORM_ECDSA_P521},
		{48, 49, OCRE_PLATFORM_ECDSA_P521},
		{66, 66, OCRE_PLATFORM_ECDSA_P521},
		{67, 66, -1},
		{66, 67, -1},
	};
	uint8_t data[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE + 2];
	uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];

	for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		const struct number r = {.data = data, .size = tests[i].r};
		const struct number s = {.data = data + r.size, .size = tests[i].s};
		enum ocre_platform_ecdsa_curve curve;

		memset(data, 1, r.size);
		memset(data + r.size, 2, s.size);

		const bool is_known = tests[i].curve >= 0 && test_has(tests[i].curve);

		TEST_ASSERT_EQUAL_INT(is_known, find_curve(&r, &s, &curve, numbers));

		if (is_known) {
			const size_t size = ocre_platform_ecdsa_get_size(curve);

			TEST_ASSERT_EQUAL_INT(tests[i].curve, curve);

			for (size_t k = 0; k < 2 * size; k++) {
				TEST_ASSERT_EQUAL_INT(k < size - r.size	      ? 0
						      : k < size	      ? 1
						      : k < 2 * size - s.size ? 0
									      : 2,
						      numbers[k]);
			}
		}
	}

	TEST_ASSERT_EQUAL_size_t(0, ocre_platform_ecdsa_get_size((enum ocre_platform_ecdsa_curve)2));
}

static void run_signature_tests(void)
{
	RUN_TEST(test_signature_hashes);
	RUN_TEST(test_signature_keys);
	RUN_TEST(test_signature_numbers);
	RUN_TEST(test_signature_curves);
	RUN_TEST(test_wycheproof_p384);
	RUN_TEST(test_wycheproof_p521);
}

#endif /* OCRE_TEST_SIGNATURES_H */
