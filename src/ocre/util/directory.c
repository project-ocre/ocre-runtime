/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "directory.h"

LOG_MODULE_REGISTER(directory, CONFIG_OCRE_LOG_LEVEL);

int ocre_util_create_directory(const char *path, struct ocre_error *error)
{
	struct stat st;

	/* It is fine if it is already there. Look first, because Zephyr logs an error if mkdir() fails. */

	if (stat(path, &st)) {
		if (!mkdir(path, 0755)) {
			LOG_INF("Created directory '%s'", path);
			return 0;
		}

		/* Somebody else could have just created it */

		const int saved_errno = errno;

		if (stat(path, &st)) {
			LOG_ERR("Failed to create directory '%s': errno=%d", path, saved_errno);
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create directory '%s': %s", path,
				       strerror(saved_errno));
			errno = saved_errno;
			return -1;
		}
	}

	if (!S_ISDIR(st.st_mode)) {
		LOG_ERR("Path '%s' is not a directory", path);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Path '%s' is not a directory", path);
		return -1;
	}

	return 0;
}

char *ocre_util_path(const char *format, ...)
{
	va_list args;

	/* clang-tidy 18 for x86-64 does not see va_start() in a file that is built for more than one program */

	va_start(args, format);
	/* NOLINTNEXTLINE(clang-analyzer-valist.Uninitialized): it was initialized in the line before */
	const int len = vsnprintf(NULL, 0, format, args);
	va_end(args);

	char *path = len < 0 ? NULL : malloc(len + 1);
	if (path) {
		va_start(args, format);
		vsnprintf(path, len + 1, format, args);
		va_end(args);
	}

	return path;
}
