/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include <ocre/platform/path.h>

/* There is no current directory, so all the paths are absolute */
char *ocre_platform_absolute_path(const char *path)
{
	return strdup(path);
}
