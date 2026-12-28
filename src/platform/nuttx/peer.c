/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <ocre/platform/access.h>
#include <ocre/platform/peer.h>

char *ocre_platform_explain_access(const char *path)
{
	/* There are no users here, so nobody else could connect either */

	(void)path;

	return NULL;
}

bool ocre_platform_is_private(int fd)
{
	(void)fd;

	return true;
}
