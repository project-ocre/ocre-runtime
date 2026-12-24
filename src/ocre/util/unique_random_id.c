/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/lstat.h>
#include <ocre/platform/random.h>

#include "../context.h"

#include "unique_random_id.h"

static char nibble_to_hex(char nibble)
{
	return nibble < 10 ? '0' + nibble : 'a' + nibble - 10;
}

int ocre_util_generate_random_id(char id[OCRE_RANDOM_ID_SIZE])
{
	if (ocre_platform_random(id, OCRE_RANDOM_ID_SIZE - 1)) {
		return -1;
	}

	for (int i = 0; i < OCRE_RANDOM_ID_SIZE - 1; i++) {
		id[i] = nibble_to_hex(id[i] & 0xf);
	}

	id[OCRE_RANDOM_ID_SIZE - 1] = '\0';

	return 0;
}

/* If Ocre stops before it removes its containers, for example because of a reset, their directories are still there.
 * And a device without a source of random numbers can get the same ones again after each boot.
 */
static int container_directory_exists(const struct ocre_context *context, const char *id)
{
	const char *working_directory = ocre_context_get_working_directory(context);
	struct stat st;

	size_t size = strlen(working_directory) + strlen("/containers/") + strlen(id) + 1;
	char *path = malloc(size);
	if (!path) {
		return -1;
	}

	snprintf(path, size, "%s/containers/%s", working_directory, id);

	int exists = ocre_platform_lstat(path, &st) == 0;

	free(path);

	return exists;
}

int ocre_util_make_unique_random_container_id(const struct ocre_context *context,
					      char container_id[OCRE_RANDOM_ID_SIZE])
{
	for (int i = 0; i < OCRE_RANDOM_ID_TRIES; i++) {
		if (ocre_util_generate_random_id(container_id)) {
			return -1;
		}

		if (ocre_context_get_container_by_id_locked(context, container_id)) {
			continue;
		}

		int exists = container_directory_exists(context, container_id);
		if (exists <= 0) {
			return exists;
		}
	}

	/* Gave up */

	return -1;
}
