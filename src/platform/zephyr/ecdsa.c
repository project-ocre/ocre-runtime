/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The signatures of the images, with the PSA functions of Mbed TLS. Its version 4 has no others. */

#include <psa/crypto.h>

#include <ocre/platform/ecdsa.h>

static psa_algorithm_t get_hash(enum ocre_platform_ecdsa_curve curve)
{
	return curve == OCRE_PLATFORM_ECDSA_P384 ? PSA_ALG_SHA_384 : PSA_ALG_SHA_512;
}

/* This checks the key too. Afterwards, it needs one of the places for keys, which the encrypted connections also use.
 */
static psa_status_t import_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key, psa_key_id_t *id)
{
	psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
	const psa_status_t status = psa_crypto_init();

	if (status != PSA_SUCCESS) {
		return status;
	}

	if (key[0] != 4) {
		return PSA_ERROR_INVALID_ARGUMENT;
	}

	psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
	psa_set_key_bits(&attributes, curve == OCRE_PLATFORM_ECDSA_P384 ? 384 : 521);
	psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
	psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(get_hash(curve)));

	return psa_import_key(&attributes, key, 1 + 2 * ocre_platform_ecdsa_get_size(curve), id);
}

enum ocre_platform_ecdsa_result ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key)
{
	psa_key_id_t id;
	psa_status_t status = import_key(curve, key, &id);

	if (status == PSA_SUCCESS) {
		return psa_destroy_key(id) == PSA_SUCCESS ? OCRE_PLATFORM_ECDSA_RIGHT : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
	}

	return status == PSA_ERROR_INVALID_ARGUMENT ? OCRE_PLATFORM_ECDSA_WRONG : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
}

int ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
			     const void *data, size_t size, uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	size_t length;
	psa_hash_operation_t operation = PSA_HASH_OPERATION_INIT;

	if (psa_crypto_init() == PSA_SUCCESS && psa_hash_setup(&operation, get_hash(curve)) == PSA_SUCCESS &&
	    psa_hash_update(&operation, start, start_size) == PSA_SUCCESS &&
	    psa_hash_update(&operation, data, size) == PSA_SUCCESS &&
	    psa_hash_finish(&operation, hash, OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE, &length) == PSA_SUCCESS) {
		return 0;
	}

	(void)psa_hash_abort(&operation);

	return -1;
}

enum ocre_platform_ecdsa_result ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve, const uint8_t *key,
							   const uint8_t *signature,
							   const uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	psa_key_id_t id;

	if (import_key(curve, key, &id) != PSA_SUCCESS) {
		return OCRE_PLATFORM_ECDSA_NOT_CHECKED;
	}

	const psa_status_t status =
		psa_verify_hash(id, PSA_ALG_ECDSA(get_hash(curve)), hash, ocre_platform_ecdsa_get_hash_size(curve),
				signature, 2 * ocre_platform_ecdsa_get_size(curve));

	/* If the key is not there anymore, something is wrong with the memory of the library */

	if (psa_destroy_key(id) != PSA_SUCCESS) {
		return OCRE_PLATFORM_ECDSA_NOT_CHECKED;
	}

	return status == PSA_SUCCESS		       ? OCRE_PLATFORM_ECDSA_RIGHT
	       : status == PSA_ERROR_INVALID_SIGNATURE ? OCRE_PLATFORM_ECDSA_WRONG
						       : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
}
