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

#include "../context.h"

#include "unique_random_id.h"

static char nibble_to_hex(char nibble)
{
	return nibble < 10 ? '0' + nibble : 'a' + nibble - 10;
}

static void generate_random_id(char *id, size_t len)
{
	if (len < 1) {
		return;
	}

	size_t i;
	for (i = 0; i < len - 1; i++) {
		id[i] = nibble_to_hex(0xf & rand() / (RAND_MAX / 16));
	}

	id[i] = '\0';
}

/* If Ocre stops before it removes its containers, for example because of a reset, their directories are still there.
 * And rand() gives the same names again after each boot.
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

int ocre_util_make_unique_random_container_id(const struct ocre_context *context, char *container_id, size_t len)
{
	char *random_id = malloc(len);
	if (!random_id) {
		return -1;
	}

	for (int i = 0; i < 100; i++) {
		generate_random_id(random_id, len);
		if (ocre_context_get_container_by_id_locked(context, random_id)) {
			continue;
		}

		int exists = container_directory_exists(context, random_id);
		if (exists < 0) {
			break;
		}

		if (!exists) {
			strcpy(container_id, random_id);
			free(random_id);
			return 0;
		}
	}

	/* Gave up */
	free(random_id);

	return -1;
}
