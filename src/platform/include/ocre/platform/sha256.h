/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_SHA256_H
#define OCRE_PLATFORM_SHA256_H

#include <stddef.h>
#include <stdint.h>

/** Bytes of a SHA-256 hash */
#define OCRE_PLATFORM_SHA256_SIZE 32

/** A hash that is being calculated. Each system has its own content for it. */
struct ocre_platform_sha256;

/**
 * @brief Start a hash
 *
 * A library for cryptography, or the hardware, needs memory or something else for each hash, so this can fail.
 *
 * @return The hash, to be freed with ocre_platform_sha256_destroy(), or NULL on failure
 */
struct ocre_platform_sha256 *ocre_platform_sha256_create(void);

/**
 * @brief Add data to a hash
 *
 * @param hash The hash
 * @param data The data
 * @param size How many bytes it has. Can be 0.
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_sha256_update(struct ocre_platform_sha256 *hash, const void *data, size_t size);

/**
 * @brief Get the result. After this, the hash can only be destroyed.
 *
 * @param hash The hash
 * @param result Where to store its OCRE_PLATFORM_SHA256_SIZE bytes
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_sha256_finish(struct ocre_platform_sha256 *hash, uint8_t *result);

/** @brief Free a hash. NULL does nothing. */
void ocre_platform_sha256_destroy(struct ocre_platform_sha256 *hash);

#endif /* OCRE_PLATFORM_SHA256_H */
