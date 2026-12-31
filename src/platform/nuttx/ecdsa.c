/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The signatures of the images, with Mbed TLS 3
 *
 * These are not its PSA functions, as on Zephyr. In a firmware without https, those would need 42 KB of flash and 10 KB
 * of static RAM more. These also have nothing in common with the encrypted connections of other threads.
 */

#include <string.h>

#include <mbedtls/ecdsa.h>
#include <mbedtls/ecp.h>
#include <mbedtls/sha512.h>

#include <ocre/platform/ecdsa.h>

struct public_key {
	mbedtls_ecp_group group;
	mbedtls_ecp_point point;
};

static void free_key(struct public_key *key)
{
	mbedtls_ecp_point_free(&key->point);
	mbedtls_ecp_group_free(&key->group);
}

/* Returns 0, or an error of Mbed TLS. Call free_key() after both. */
static int read_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *data, struct public_key *key)
{
	mbedtls_ecp_group_init(&key->group);
	mbedtls_ecp_point_init(&key->point);

	if (data[0] != 4) {
		return MBEDTLS_ERR_ECP_INVALID_KEY;
	}

	int rc = mbedtls_ecp_group_load(&key->group, curve == OCRE_PLATFORM_ECDSA_P384 ? MBEDTLS_ECP_DP_SECP384R1
										       : MBEDTLS_ECP_DP_SECP521R1);

	if (!rc) {
		rc = mbedtls_ecp_point_read_binary(&key->group, &key->point, data,
						   1 + 2 * ocre_platform_ecdsa_get_size(curve));
	}

	return rc ? rc : mbedtls_ecp_check_pubkey(&key->group, &key->point);
}

enum ocre_platform_ecdsa_result ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key)
{
	struct public_key public_key;
	const int rc = read_key(curve, key, &public_key);

	free_key(&public_key);

	return !rc				   ? OCRE_PLATFORM_ECDSA_RIGHT
	       : rc == MBEDTLS_ERR_ECP_INVALID_KEY ? OCRE_PLATFORM_ECDSA_WRONG
						   : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
}

int ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
			     const void *data, size_t size, uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	mbedtls_sha512_context context;
	uint8_t result[64];

	mbedtls_sha512_init(&context);

	/* SHA-384 is SHA-512 with another start, and without the end of the result */

	const int ret = !mbedtls_sha512_starts(&context, curve == OCRE_PLATFORM_ECDSA_P384) &&
					!mbedtls_sha512_update(&context, start, start_size) &&
					!mbedtls_sha512_update(&context, data, size) &&
					!mbedtls_sha512_finish(&context, result)
				? 0
				: -1;

	mbedtls_sha512_free(&context);

	if (!ret) {
		memcpy(hash, result, ocre_platform_ecdsa_get_hash_size(curve));
	}

	return ret;
}

enum ocre_platform_ecdsa_result ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve, const uint8_t *key,
							   const uint8_t *signature,
							   const uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	struct public_key public_key;
	mbedtls_mpi r;
	mbedtls_mpi s;
	const size_t size = ocre_platform_ecdsa_get_size(curve);

	mbedtls_mpi_init(&r);
	mbedtls_mpi_init(&s);

	int rc = read_key(curve, key, &public_key);

	if (!rc) {
		rc = mbedtls_mpi_read_binary(&r, signature, size);
	}

	if (!rc) {
		rc = mbedtls_mpi_read_binary(&s, signature + size, size);
	}

	/* This also refuses the numbers that are 0 or too large */

	if (!rc) {
		rc = mbedtls_ecdsa_verify(&public_key.group, hash, ocre_platform_ecdsa_get_hash_size(curve),
					  &public_key.point, &r, &s);
	}

	mbedtls_mpi_free(&s);
	mbedtls_mpi_free(&r);
	free_key(&public_key);

	return !rc				     ? OCRE_PLATFORM_ECDSA_RIGHT
	       : rc == MBEDTLS_ERR_ECP_VERIFY_FAILED ? OCRE_PLATFORM_ECDSA_WRONG
						     : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
}
