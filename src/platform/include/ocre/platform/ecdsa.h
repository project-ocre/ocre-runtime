/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_ECDSA_H
#define OCRE_PLATFORM_ECDSA_H

#include <stddef.h>
#include <stdint.h>

#include <ocre/platform/config.h>

/**
 * @file
 * @brief Checks signatures of the type ECDSA with the curves P-384 and P-521
 *
 * A firmware can be without one of them, with CONFIG_OCRE_SIGNATURE_P384 and CONFIG_OCRE_SIGNATURE_P521. Without both,
 * it knows no signatures, and these functions do not exist.
 */

#if defined(CONFIG_OCRE_SIGNATURE_P384) || defined(CONFIG_OCRE_SIGNATURE_P521)
/** This build can check signatures, with at least one of the curves */
#define OCRE_PLATFORM_HAS_ECDSA 1
#endif

/** The type of a key. Each one has its own hash. */
enum ocre_platform_ecdsa_curve {
	OCRE_PLATFORM_ECDSA_P384, /**< With SHA-384 */
	OCRE_PLATFORM_ECDSA_P521, /**< With SHA-512 */
};

/** What a check has found */
enum ocre_platform_ecdsa_result {
	OCRE_PLATFORM_ECDSA_RIGHT,
	OCRE_PLATFORM_ECDSA_WRONG,
	OCRE_PLATFORM_ECDSA_NOT_CHECKED, /**< There was not enough memory, or the library has failed */
};

/** Bytes of a number of the largest curve */
#define OCRE_PLATFORM_ECDSA_MAX_SIZE	   66

/** Bytes of the largest public key: 4, and the numbers X and Y, the largest byte first */
#define OCRE_PLATFORM_ECDSA_MAX_POINT_SIZE (1 + 2 * OCRE_PLATFORM_ECDSA_MAX_SIZE)

/** Bytes of the largest hash */
#define OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE  64

/** @brief Bytes of each number of a key and of a signature. 0 if this build does not have the curve. */
static inline size_t ocre_platform_ecdsa_get_size(enum ocre_platform_ecdsa_curve curve)
{
#ifdef CONFIG_OCRE_SIGNATURE_P384
	if (curve == OCRE_PLATFORM_ECDSA_P384) {
		return 48;
	}
#endif

#ifdef CONFIG_OCRE_SIGNATURE_P521
	if (curve == OCRE_PLATFORM_ECDSA_P521) {
		return 66;
	}
#endif

	(void)curve;

	return 0;
}

/** @brief Bytes of the hash of a curve */
static inline size_t ocre_platform_ecdsa_get_hash_size(enum ocre_platform_ecdsa_curve curve)
{
	return curve == OCRE_PLATFORM_ECDSA_P384 ? 48 : 64;
}

/**
 * @brief Check that a public key is a point of the curve
 *
 * @param curve A curve that this build has
 * @param key 4, X and Y
 */
enum ocre_platform_ecdsa_result ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key);

/**
 * @brief Make the hash that the signatures of a curve are for
 *
 * @param curve A curve that this build has
 * @param start The first part of the data
 * @param start_size Its size
 * @param data The rest
 * @param size Its size
 * @param[out] hash The result, with ocre_platform_ecdsa_get_hash_size() bytes
 *
 * @return 0 on success, -1 if there is not enough memory, or if the library has failed
 */
int ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
			     const void *data, size_t size, uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE]);

/**
 * @brief Check if the owner of a key has signed the data with this hash
 *
 * @param curve A curve that this build has
 * @param key A key that ocre_platform_ecdsa_check_key() has found right. With another one, the result is never
 * OCRE_PLATFORM_ECDSA_RIGHT.
 * @param signature The numbers r and s
 * @param hash From ocre_platform_ecdsa_hash()
 */
enum ocre_platform_ecdsa_result ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve, const uint8_t *key,
							   const uint8_t *signature,
							   const uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE]);

#endif /* OCRE_PLATFORM_ECDSA_H */
