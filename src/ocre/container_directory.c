/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "container_directory.h"
#include "util/rm_rf.h"

LOG_MODULE_REGISTER(container_directory, CONFIG_OCRE_LOG_LEVEL);

/* It starts with a dot, so it is not a valid name for a container */
#define TRASH_NAME  "/.removed-"
#define TRASH_COUNT 1000

/* Move the directory out of the way. Returns the new path, to be freed, or NULL if it is still in the same place. */
static char *move_to_trash(const char *path)
{
	const char *name = strrchr(path, '/');
	if (!name) {
		return NULL;
	}

	int parent_len = name - path;
	size_t size = parent_len + sizeof(TRASH_NAME "1000");

	char *trash = malloc(size);
	if (!trash) {
		return NULL;
	}

	for (int i = 0; i < TRASH_COUNT; i++) {
		snprintf(trash, size, "%.*s" TRASH_NAME "%d", parent_len, path, i);

		/* If it works, nobody else is using this name. The empty directory is replaced. */

		if (!mkdir(trash, 0700)) {
			if (!rename(path, trash)) {
				return trash;
			}

			rmdir(trash);
			break;
		}

		if (errno != EEXIST) {
			break;
		}
	}

	free(trash);

	return NULL;
}

int ocre_container_directory_remove(const char *path)
{
	char *trash = move_to_trash(path);
	if (!trash) {
		return ocre_util_rm_rf(path);
	}

	const int rc = ocre_util_rm_rf(trash);
	if (rc) {
		LOG_WRN("Failed to remove all the files in '%s': errno=%d", trash, errno);
	}

	free(trash);

	return rc ? 1 : 0;
}
