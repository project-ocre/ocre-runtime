/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/path.h>

/* There is no current directory, so all the paths are absolute */
char *ocre_platform_absolute_path(const char *path)
{
	return strdup(path);
}

/* There are no symbolic links either, so this only needs the text */
char *ocre_platform_real_path(const char *path)
{
	size_t len = 0;

	/* The result is not longer than the path with one more '/' */

	char *result = malloc(strlen(path) + 2);
	if (!result) {
		errno = ENOMEM;
		return NULL;
	}

	while (*path) {
		const size_t part = strcspn(path, "/");

		if (part == 2 && !strncmp(path, "..", part)) {
			while (len && result[--len] != '/') {
			}
		} else if (part && !(part == 1 && *path == '.')) {
			result[len++] = '/';
			memcpy(result + len, path, part);
			len += part;
		}

		path += part;
		path += *path == '/';
	}

	if (!len) {
		result[len++] = '/';
	}

	result[len] = '\0';

	return result;
}
