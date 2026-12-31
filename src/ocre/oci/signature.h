/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_SIGNATURE_H
#define OCRE_OCI_SIGNATURE_H

#include <stddef.h>
#include <stdint.h>

#include <ocre/platform/ecdsa.h>

#include "document.h"

/**
 * @file
 * @brief The signatures of an image, in the format of cosign 3 with a key pair
 *
 * A signature is a small image of its own, which names the signed one. Its only layer is a "bundle": a JSON document
 * with a text and its signature of the type ECDSA. The text has the digest of the signed image. Nothing else of it is
 * believed, for example names and times.
 */

struct ocre_error;
struct ocre_oci_keys;

/** The type of the layer, and of the image with it */
#define OCRE_OCI_SIGNATURE_TYPE	    "application/vnd.dev.sigstore.bundle.v0.3+json"

/** How large a bundle can be. The ones of cosign have less than 1 KB. */
#define OCRE_OCI_MAX_SIGNATURE_SIZE 8192

/** How many are kept for an image */
#define OCRE_OCI_MAX_SIGNATURES	    8

/** The bundles of an image, as they came. Each one ends with a zero. The file "signature" has the same content. */
struct ocre_oci_signatures {
	char *text; /**< NULL if there is none */
	size_t size;
	size_t count;
};

/** What a check has found, the best one first */
enum ocre_oci_signature_result {
	OCRE_OCI_SIGNED,
	OCRE_OCI_SIGNED_BY_OTHERS, /**< With a key that is not one of ours */
	OCRE_OCI_NOT_SIGNED,
	OCRE_OCI_NOT_CHECKED, /**< There was not enough memory, or the library for the check has failed */
};

#ifdef OCRE_PLATFORM_HAS_ECDSA

/**
 * @brief Read the manifest of a signature
 *
 * @param text The document
 * @param size Its size
 * @param[out] subject The digest of the image that is signed
 * @param[out] bundle The layer with the signature
 *
 * @return 0 on success, -1 if this is not the manifest of a signature
 */
int ocre_oci_signature_parse(const char *text, size_t size, uint8_t subject[OCRE_OCI_DIGEST_SIZE],
			     struct ocre_oci_descriptor *bundle);

/** @brief Add a bundle, if it is not there yet. Returns 0 on success, -1 if there is not enough memory */
int ocre_oci_signatures_add(struct ocre_oci_signatures *signatures, const char *bundle, size_t size);

/** @brief Read the ones of a stored image. Returns 0 on success, also if it has none. -1 on failure, with errno. */
int ocre_oci_signatures_read(const char *images_dir, const char *dir, struct ocre_oci_signatures *signatures);

/** @brief Free the memory */
void ocre_oci_signatures_free(struct ocre_oci_signatures *signatures);

/**
 * @brief Check if the owner of one of the keys has signed an image
 *
 * One valid signature is enough. A signature is only compared with the keys of its type.
 *
 * @param signatures The signatures
 * @param digest The digest of the image
 * @param keys The keys
 * @param[out] name The name of the key, which is valid as long as the keys. Only if the image is signed. Can be NULL.
 *
 * @return The best result of all the signatures
 */
enum ocre_oci_signature_result ocre_oci_signatures_check(const struct ocre_oci_signatures *signatures,
							 const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
							 const struct ocre_oci_keys *keys, const char **name);

/** @brief Tell why an image is refused. Always returns -1. */
int ocre_oci_signature_explain(enum ocre_oci_signature_result result, struct ocre_error *error);

#else

/* No image has a signature. The compiler then removes the code that uses these. */

static inline int ocre_oci_signature_parse(const char *text, size_t size, uint8_t subject[OCRE_OCI_DIGEST_SIZE],
					   struct ocre_oci_descriptor *bundle)
{
	(void)text;
	(void)size;
	(void)subject;
	(void)bundle;

	return -1;
}

static inline int ocre_oci_signatures_read(const char *images_dir, const char *dir,
					   struct ocre_oci_signatures *signatures)
{
	(void)images_dir;
	(void)dir;
	*signatures = (struct ocre_oci_signatures){0};

	return 0;
}

static inline void ocre_oci_signatures_free(struct ocre_oci_signatures *signatures)
{
	(void)signatures;
}

static inline enum ocre_oci_signature_result ocre_oci_signatures_check(const struct ocre_oci_signatures *signatures,
								       const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
								       const struct ocre_oci_keys *keys,
								       const char **name)
{
	(void)signatures;
	(void)digest;
	(void)keys;
	(void)name;

	return OCRE_OCI_NOT_SIGNED;
}

static inline int ocre_oci_signature_explain(enum ocre_oci_signature_result result, struct ocre_error *error)
{
	(void)result;
	(void)error;

	return -1;
}

#endif

#endif /* OCRE_OCI_SIGNATURE_H */
