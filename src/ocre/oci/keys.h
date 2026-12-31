/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_KEYS_H
#define OCRE_OCI_KEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ocre/platform/ecdsa.h>

/**
 * @file
 * @brief The public keys of the people whose images are accepted
 *
 * They are in the directory "trust" of the configuration. Each file there has to be a key in the PEM format, except if
 * its name begins with a '.'. A firmware can have more of them in itself.
 *
 * By default, they only tell who has signed an image, and an image without a signature is accepted too. After
 * ocre_oci_keys_require(true), or with CONFIG_OCRE_ONLY_SIGNED_IMAGES, only images with a signature of one of them are
 * accepted. Then no image is accepted if there is no key, or if one is not valid.
 *
 * The keys are of the type ECDSA P-384 or P-521. A firmware without both of them looks at no key.
 */

struct ocre_error;

/** The name of the keys that are a part of the firmware */
#define OCRE_OCI_FIRMWARE_KEY "firmware"

/** A public key */
struct ocre_oci_key {
	char *name; /**< The path of its file, or OCRE_OCI_FIRMWARE_KEY */
	enum ocre_platform_ecdsa_curve curve;
	uint8_t point[OCRE_PLATFORM_ECDSA_MAX_POINT_SIZE]; /**< As ocre_platform_ecdsa_verify() needs it */
};

/** All of them */
struct ocre_oci_keys {
	size_t count;
	struct ocre_oci_key *keys;
};

#ifdef OCRE_PLATFORM_HAS_ECDSA

/**
 * @brief Read the keys
 *
 * If something cannot be read, or is not a key, this fails. If the keys are required, it also fails without any.
 *
 * @param config_dir The directory of the configuration. It does not have to exist.
 * @param[out] keys To be freed with ocre_oci_keys_free(), but not after a failure
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_oci_keys_read(const char *config_dir, struct ocre_oci_keys *keys, struct ocre_error *error);

/**
 * @brief Choose if only images with a signature of one of the keys are accepted
 *
 * This is for the whole process, and for the ones that it creates with fork(). Call it before other threads start.
 */
void ocre_oci_keys_require(bool required);

/** @brief Tell if only images with a signature of one of the keys are accepted */
bool ocre_oci_keys_are_required(void);

/**
 * @brief Write a warning into the log if the keys are required, but ocre_oci_keys_read() fails
 *
 * Then all the images are refused. This is for the start, so that nobody only notices it when an image is needed.
 */
void ocre_oci_keys_warn(const char *config_dir);

/** @brief Free the memory of the keys */
void ocre_oci_keys_free(struct ocre_oci_keys *keys);

#else

#ifdef CONFIG_OCRE_ONLY_SIGNED_IMAGES
#error CONFIG_OCRE_ONLY_SIGNED_IMAGES needs CONFIG_OCRE_SIGNATURE_P384 or CONFIG_OCRE_SIGNATURE_P521, and they need Mbed TLS
#endif

/* A firmware without signatures accepts all the images. The compiler then removes the code that uses these. */

static inline int ocre_oci_keys_read(const char *config_dir, struct ocre_oci_keys *keys, struct ocre_error *error)
{
	(void)config_dir;
	(void)error;
	*keys = (struct ocre_oci_keys){0};

	return 0;
}

static inline void ocre_oci_keys_require(bool required)
{
	(void)required;
}

static inline bool ocre_oci_keys_are_required(void)
{
	return false;
}

static inline void ocre_oci_keys_warn(const char *config_dir)
{
	(void)config_dir;
}

static inline void ocre_oci_keys_free(struct ocre_oci_keys *keys)
{
	(void)keys;
}

#endif

#endif /* OCRE_OCI_KEYS_H */
