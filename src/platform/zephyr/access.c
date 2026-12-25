/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/access.h>

/* There are no users */
bool ocre_platform_may_read_directory(const char *path, char *user, size_t size)
{
	(void)path;
	(void)user;
	(void)size;

	return true;
}
