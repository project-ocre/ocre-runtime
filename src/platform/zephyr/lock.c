/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/lock.h>

/* There is a single process in Zephyr, and ocre_create_context() already refuses to use a directory twice */

int ocre_platform_lock_directory(const char *path, bool shared)
{
	return 0;
}

void ocre_platform_unlock_directory(int handle)
{
}
