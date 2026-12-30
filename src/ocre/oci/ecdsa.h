/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_ECDSA_H
#define OCRE_OCI_ECDSA_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @file
 * @brief Checks signatures of the type ECDSA with the curve P-256
 *
 * This does not use the library for TLS, because not every program has one. It needs no memory of the heap.
 */

/** Bytes of a public key: X and Y. The ones of a signature are r and s. Each number has 32 bytes, the largest first. */
#define OCRE_OCI_ECDSA_SIZE 64

/** @brief Check that a public key is a point of the curve */
bool ocre_oci_ecdsa_is_key(const uint8_t key[OCRE_OCI_ECDSA_SIZE]);

/** @brief Check if the owner of a key has signed the data with this SHA-256 hash */
bool ocre_oci_ecdsa_verify(const uint8_t key[OCRE_OCI_ECDSA_SIZE], const uint8_t signature[OCRE_OCI_ECDSA_SIZE],
			   const uint8_t hash[32]);

#endif /* OCRE_OCI_ECDSA_H */
