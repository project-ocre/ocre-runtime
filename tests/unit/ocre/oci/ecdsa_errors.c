/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The checks of the signatures if something else is wrong. Each system has another library for them. tests/signatures
 * has the signatures alone.
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#ifndef OCRE_TEST_BOARD_DIRECTORY
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#endif

#include <ocre/platform/ecdsa.h>

#include "fail_alloc.h"
#include "skipped.h"

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
}

#ifdef OCRE_TEST_BOARD_DIRECTORY

/* One check of Mbed TLS has thousands of allocations. So look at the first ones, and then at less and less of them. */
static int next_allocation(int n)
{
	return n + 1 + n / 4;
}

static void add_old_error(void)
{
}

static bool has_old_error(void)
{
	return false;
}

static void use_our_allocations(void)
{
}

#else

static int next_allocation(int n)
{
	return n + 1;
}

/* An old error, which must not be the reason for the result */
static void add_old_error(void)
{
	ERR_raise(ERR_LIB_EC, EC_R_POINT_AT_INFINITY);
}

static bool has_old_error(void)
{
	return ERR_peek_error() != 0;
}

/* OpenSSL is a shared library, so the linker cannot replace its malloc(). But it has its own way. */

static void *test_malloc(size_t size, const char *file, int line)
{
	(void)file;
	(void)line;

	return malloc(size);
}

static void *test_realloc(void *data, size_t size, const char *file, int line)
{
	(void)file;
	(void)line;

	return realloc(data, size);
}

static void test_free(void *data, const char *file, int line)
{
	(void)file;
	(void)line;
	free(data);
}

static void use_our_allocations(void)
{
	/* OpenSSL only accepts this before it does anything else */

	if (!CRYPTO_set_mem_functions(test_malloc, test_realloc, test_free)) {
		abort();
	}
}

#endif

/* Something that is right, and the same with a mistake */
struct example {
	enum ocre_platform_ecdsa_curve curve;
	uint8_t key[1 + 2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t wrong_key[1 + 2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];
	uint8_t wrong_hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];
};

#define G_384                                                                                                          \
	"aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7"             \
	"3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f"
#define X_521                                                                                                          \
	"00c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ff"             \
	"a8de3348b3c1856a429bf97e7e31c2e5bd66"
#define Y_G_521                                                                                                        \
	"011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad"             \
	"0761353c7086a272c24088be94769fd16650"

static void make_example(enum ocre_platform_ecdsa_curve curve, struct example *example)
{
	/* The point of the curve that all the others are made from */

	static const char *const keys[] = {"04" G_384, "04" X_521 Y_G_521};
	const size_t size = ocre_platform_ecdsa_get_size(curve);

	*example = (struct example){.curve = curve, .wrong_hash = {[5] = 1}};
	TEST_ASSERT_EQUAL_size_t(2 * (1 + 2 * size), strlen(keys[curve]));

	for (size_t i = 0; i < 1 + 2 * size; i++) {
		const char digits[] = {keys[curve][2 * i], keys[curve][2 * i + 1], '\0'};

		example->key[i] = (uint8_t)strtoul(digits, NULL, 16);
	}

	/* With a hash of 0 and r = s, the point of the check is the key itself. So r has to be its X. */

	memcpy(example->numbers, example->key + 1, size);
	memcpy(example->numbers + size, example->key + 1, size);
	memcpy(example->wrong_key, example->key, sizeof(example->key));
	example->wrong_key[size] ^= 1;
}

enum action {
	CHECK_RIGHT_KEY,
	CHECK_WRONG_KEY,
	VERIFY_RIGHT,
	VERIFY_WRONG,
	HASH,
	ACTIONS,
};

static enum ocre_platform_ecdsa_result run(const struct example *example, enum action action)
{
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];

	switch (action) {
		case CHECK_RIGHT_KEY:
			return ocre_platform_ecdsa_check_key(example->curve, example->key);
		case CHECK_WRONG_KEY:
			return ocre_platform_ecdsa_check_key(example->curve, example->wrong_key);
		case VERIFY_RIGHT:
			return ocre_platform_ecdsa_verify(example->curve, example->key, example->numbers,
							  example->hash);
		case VERIFY_WRONG:
			return ocre_platform_ecdsa_verify(example->curve, example->key, example->numbers,
							  example->wrong_hash);
		default:
			return ocre_platform_ecdsa_hash(example->curve, "a", 1, "b", 1, hash)
				       ? OCRE_PLATFORM_ECDSA_NOT_CHECKED
				       : OCRE_PLATFORM_ECDSA_RIGHT;
	}
}

/* Without memory, a wrong signature is never right, and a right one is never wrong */
static void test_no_memory(void)
{
	static struct example example;

	for (int curve = OCRE_PLATFORM_ECDSA_P384; curve <= OCRE_PLATFORM_ECDSA_P521; curve++) {
		make_example(curve, &example);

		for (int action = 0; action < ACTIONS; action++) {
			const bool is_wrong = action == CHECK_WRONG_KEY || action == VERIFY_WRONG;
			const enum ocre_platform_ecdsa_result expected =
				is_wrong ? OCRE_PLATFORM_ECDSA_WRONG : OCRE_PLATFORM_ECDSA_RIGHT;
			int not_checked = 0;

			/* The first time, the library also creates what it keeps */

			TEST_ASSERT_EQUAL_INT(expected, run(&example, action));

			for (int all = 0; all < 2; all++) {
				bool failed = true;

				for (int i = 1; failed; i = next_allocation(i)) {
					char message[64];

					add_old_error();
					(all ? fail_alloc_from : fail_alloc_start)(i);

					const enum ocre_platform_ecdsa_result result = run(&example, action);

					failed = fail_alloc_stop();
					snprintf(message, sizeof(message), "curve %d, action %d, allocation %d", curve,
						 action, i);
					TEST_ASSERT_FALSE_MESSAGE(has_old_error(), message);

					if (result == OCRE_PLATFORM_ECDSA_NOT_CHECKED) {
						TEST_ASSERT_TRUE_MESSAGE(failed, message);
						not_checked++;
					} else {
						TEST_ASSERT_EQUAL_INT_MESSAGE(expected, result, message);
					}
				}
			}

			/* Mbed TLS makes a hash without any allocation */
#ifdef OCRE_TEST_BOARD_DIRECTORY
			if (action == HASH) {
				continue;
			}
#endif

			TEST_ASSERT_GREATER_THAN_INT(0, not_checked);
		}
	}
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* An error of somebody else in the same thread is not taken for one of the check. Afterwards, the list is empty. */
static void test_old_errors(void)
{
	static struct example example;

	make_example(OCRE_PLATFORM_ECDSA_P384, &example);

	for (int action = 0; action < ACTIONS; action++) {
		const enum ocre_platform_ecdsa_result expected = run(&example, action);

		ERR_raise(ERR_LIB_USER, ERR_R_MALLOC_FAILURE);
		TEST_ASSERT_EQUAL_INT(expected, run(&example, action));
		TEST_ASSERT_EQUAL(0, ERR_peek_error());
	}
}
#else
SKIPPED_TEST(test_old_errors, "Only OpenSSL has a list with the errors of a thread")
#endif

int main(void)
{
	use_our_allocations();

	UNITY_BEGIN();
	RUN_TEST(test_no_memory);
	RUN_TEST(test_old_errors);
	return UNITY_END();
}
