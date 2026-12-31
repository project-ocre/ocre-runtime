/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The signatures of the images, with OpenSSL */

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/obj_mac.h>
#include <openssl/params.h>

#include <ocre/platform/ecdsa.h>

/* The functions of OpenSSL leave their errors in a list, where the next user of OpenSSL in this thread would find them.
 * This can be the encryption of a download, or of the remote control. So each function here empties it at the end.
 */

static const EVP_MD *get_hash(enum ocre_platform_ecdsa_curve curve)
{
	return curve == OCRE_PLATFORM_ECDSA_P384 ? EVP_sha384() : EVP_sha512();
}

/* OpenSSL checks the point of a key too, but it does not tell if the point is wrong, or if there was not enough memory.
 * So calculate it here: y^2 = (x^2 + a) x + b. Each point of these curves is a valid key.
 */
enum ocre_platform_ecdsa_result ocre_platform_ecdsa_check_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key)
{
	const int size = (int)ocre_platform_ecdsa_get_size(curve);
	enum ocre_platform_ecdsa_result result = OCRE_PLATFORM_ECDSA_NOT_CHECKED;
	EC_GROUP *group = EC_GROUP_new_by_curve_name(curve == OCRE_PLATFORM_ECDSA_P384 ? NID_secp384r1 : NID_secp521r1);
	BN_CTX *context = BN_CTX_new();

	if (group && context) {
		BN_CTX_start(context);

		BIGNUM *prime = BN_CTX_get(context);
		BIGNUM *a = BN_CTX_get(context);
		BIGNUM *b = BN_CTX_get(context);
		BIGNUM *x = BN_CTX_get(context);
		BIGNUM *y = BN_CTX_get(context);
		BIGNUM *left = BN_CTX_get(context);
		BIGNUM *right = BN_CTX_get(context);

		/* If one of them is NULL, the last one is NULL too */

		if (right && EC_GROUP_get_curve(group, prime, a, b, context) && BN_bin2bn(key + 1, size, x) &&
		    BN_bin2bn(key + 1 + size, size, y) && BN_mod_sqr(left, y, prime, context) &&
		    BN_mod_sqr(right, x, prime, context) && BN_mod_add(right, right, a, prime, context) &&
		    BN_mod_mul(right, right, x, prime, context) && BN_mod_add(right, right, b, prime, context)) {
			result = key[0] == 4 && BN_cmp(x, prime) < 0 && BN_cmp(y, prime) < 0 && !BN_cmp(left, right)
					 ? OCRE_PLATFORM_ECDSA_RIGHT
					 : OCRE_PLATFORM_ECDSA_WRONG;
		}

		BN_CTX_end(context);
	}

	BN_CTX_free(context);
	EC_GROUP_free(group);
	ERR_clear_error();

	return result;
}

int ocre_platform_ecdsa_hash(enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size,
			     const void *data, size_t size, uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	EVP_MD_CTX *context = EVP_MD_CTX_new();
	const int ret = context && EVP_DigestInit_ex(context, get_hash(curve), NULL) == 1 &&
					EVP_DigestUpdate(context, start, start_size) == 1 &&
					EVP_DigestUpdate(context, data, size) == 1 &&
					EVP_DigestFinal_ex(context, hash, NULL) == 1
				? 0
				: -1;

	EVP_MD_CTX_free(context);
	ERR_clear_error();

	return ret;
}

static EVP_PKEY *make_key(enum ocre_platform_ecdsa_curve curve, const uint8_t *key)
{
	char *name = curve == OCRE_PLATFORM_ECDSA_P384 ? SN_secp384r1 : SN_secp521r1;
	const size_t size = 1 + 2 * ocre_platform_ecdsa_get_size(curve);
	OSSL_PARAM parameters[] = {
		OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, name, 0),
		OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, (void *)key, size),
		OSSL_PARAM_construct_end(),
	};
	EVP_PKEY *result = NULL;
	EVP_PKEY_CTX *context = EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL);

	if (!context || EVP_PKEY_fromdata_init(context) != 1 ||
	    EVP_PKEY_fromdata(context, &result, EVP_PKEY_PUBLIC_KEY, parameters) != 1) {
		EVP_PKEY_free(result);
		result = NULL;
	}

	EVP_PKEY_CTX_free(context);

	return result;
}

/* OpenSSL wants the numbers in the form of ASN.1. Returns their size, or 0 on failure. */
static size_t make_signature(const uint8_t *numbers, int size, unsigned char **text)
{
	ECDSA_SIG *signature = ECDSA_SIG_new();
	BIGNUM *r = BN_bin2bn(numbers, size, NULL);
	BIGNUM *s = BN_bin2bn(numbers + size, size, NULL);
	int text_size = 0;

	if (signature && r && s && ECDSA_SIG_set0(signature, r, s) == 1) {
		/* They belong to the signature now */

		r = NULL;
		s = NULL;
		text_size = i2d_ECDSA_SIG(signature, text);
	}

	BN_free(r);
	BN_free(s);
	ECDSA_SIG_free(signature);

	return text_size > 0 ? (size_t)text_size : 0;
}

enum ocre_platform_ecdsa_result ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve, const uint8_t *key,
							   const uint8_t *signature,
							   const uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE])
{
	unsigned char *text = NULL;
	const size_t size = make_signature(signature, (int)ocre_platform_ecdsa_get_size(curve), &text);
	EVP_PKEY *public_key = make_key(curve, key);
	EVP_PKEY_CTX *context = public_key ? EVP_PKEY_CTX_new_from_pkey(NULL, public_key, NULL) : NULL;

	int ret = -1;

	if (size && context && EVP_PKEY_verify_init(context) == 1 &&
	    EVP_PKEY_CTX_set_signature_md(context, get_hash(curve)) == 1) {
		ERR_clear_error();
		ret = EVP_PKEY_verify(context, text, size, hash, ocre_platform_ecdsa_get_hash_size(curve));

		/* What is negative is a failure of OpenSSL, except for this: a wrong signature can lead to a point that
		 * has no numbers.
		 */

		const unsigned long error = ERR_peek_error();

		if (ret < 0 && ERR_GET_LIB(error) == ERR_LIB_EC && ERR_GET_REASON(error) == EC_R_POINT_AT_INFINITY) {
			ret = 0;
		}
	}

	EVP_PKEY_CTX_free(context);
	EVP_PKEY_free(public_key);
	OPENSSL_free(text);
	ERR_clear_error();

	return ret == 1	  ? OCRE_PLATFORM_ECDSA_RIGHT
	       : ret == 0 ? OCRE_PLATFORM_ECDSA_WRONG
			  : OCRE_PLATFORM_ECDSA_NOT_CHECKED;
}
