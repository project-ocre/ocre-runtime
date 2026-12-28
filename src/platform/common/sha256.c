/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Without a library for cryptography. A system that has one, or hardware for it, can have its own file. */

#include <stdlib.h>

#include <ocre/platform/sha256.h>

#include "../../ocre/sha256/sha256.h"

struct ocre_platform_sha256 {
	struct sha256_buff buffer;
};

struct ocre_platform_sha256 *ocre_platform_sha256_create(void)
{
	struct ocre_platform_sha256 *hash = malloc(sizeof(*hash));

	if (hash) {
		ocre_util_sha256_init(&hash->buffer);
	}

	return hash;
}

int ocre_platform_sha256_update(struct ocre_platform_sha256 *hash, const void *data, size_t size)
{
	ocre_util_sha256_update(&hash->buffer, data, size);

	return 0;
}

int ocre_platform_sha256_finish(struct ocre_platform_sha256 *hash, uint8_t *result)
{
	ocre_util_sha256_finalize(&hash->buffer);
	ocre_util_sha256_read(&hash->buffer, result);

	return 0;
}

void ocre_platform_sha256_destroy(struct ocre_platform_sha256 *hash)
{
	free(hash);
}
