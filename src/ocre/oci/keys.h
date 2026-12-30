/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_KEYS_H
#define OCRE_OCI_KEYS_H

#include <stddef.h>
#include <stdint.h>

#include "ecdsa.h"

/**
 * @file
 * @brief The public keys of the people whose images are accepted
 *
 * They are in the directory "trust" of the configuration. Each file there has to be a key in the PEM format, except if
 * its name begins with a '.'. A firmware can have more of them in itself.
 */

struct ocre_error;

/** The name of the keys that are a part of the firmware */
#define OCRE_OCI_FIRMWARE_KEY "firmware"

/** A public key */
struct ocre_oci_key {
	char *name; /**< The path of its file, or OCRE_OCI_FIRMWARE_KEY */
	uint8_t point[OCRE_OCI_ECDSA_SIZE];
};

/** All of them. Without any, Ocre also accepts images that are not signed. */
struct ocre_oci_keys {
	size_t count;
	struct ocre_oci_key *keys;
};

/**
 * @brief Read the keys
 *
 * If something cannot be read, or is not a key, this fails. Otherwise, a mistake could make Ocre accept everything.
 *
 * @param config_dir The directory of the configuration. It does not have to exist.
 * @param[out] keys To be freed with ocre_oci_keys_free(), but not after a failure
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_oci_keys_read(const char *config_dir, struct ocre_oci_keys *keys, struct ocre_error *error);

/** @brief Free the memory of the keys */
void ocre_oci_keys_free(struct ocre_oci_keys *keys);

#endif /* OCRE_OCI_KEYS_H */
