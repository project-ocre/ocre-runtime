/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/fs/fs.h>

#include <ocre/platform/free_space.h>

int ocre_platform_get_free_space(const char *path, uint64_t *size)
{
	struct fs_statvfs st;

	if (fs_statvfs(path, &st)) {
		return -1;
	}

	*size = (uint64_t)st.f_bfree * st.f_frsize;

	return 0;
}

int ocre_platform_reserve_space(int fd, uint64_t size)
{
	/* The file systems for flash cannot do this */

	(void)fd;
	(void)size;

	return 0;
}
