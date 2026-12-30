/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>

#include <ocre/platform/path.h>

char *ocre_platform_absolute_path(const char *path)
{
	return *path == '/' ? strdup(path) : realpath(path, NULL);
}

char *ocre_platform_real_path(const char *path)
{
	return realpath(path, NULL);
}
