/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ecdsa.h"

/* The library for TLS of a firmware can have the same code, so the names are different here */

#define p256_gen_keypair	ocre_p256_gen_keypair
#define p256_ecdh_shared_secret ocre_p256_ecdh_shared_secret
#define p256_ecdsa_sign		ocre_p256_ecdsa_sign
#define p256_ecdsa_verify	ocre_p256_ecdsa_verify

#include "../../p256-m/p256-m.h"

/* Only a private key needs random numbers, and there is none here */

#define p256_generate_random(output, size) ((void)(output), (void)(size), -1)

#include "../../p256-m/p256-m.c"

bool ocre_oci_ecdsa_is_key(const uint8_t key[OCRE_OCI_ECDSA_SIZE])
{
	uint32_t x[8];
	uint32_t y[8];

	return !point_from_bytes(x, y, key);
}

bool ocre_oci_ecdsa_verify(const uint8_t key[OCRE_OCI_ECDSA_SIZE], const uint8_t signature[OCRE_OCI_ECDSA_SIZE],
			   const uint8_t hash[32])
{
	return p256_ecdsa_verify(signature, key, hash, 32) == P256_SUCCESS;
}
