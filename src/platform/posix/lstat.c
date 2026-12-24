/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/stat.h>

int ocre_platform_lstat(const char *path, struct stat *buf)
{
	return lstat(path, buf);
}
