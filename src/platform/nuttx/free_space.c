/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/statfs.h>

#include <ocre/platform/free_space.h>

int ocre_platform_get_free_space(const char *path, uint64_t *size)
{
	struct statfs st;

	/* A tmpfs can become larger, and only says what it has now */

	if (statfs(path, &st) || st.f_type == TMPFS_MAGIC) {
		return -1;
	}

	*size = (uint64_t)st.f_bavail * st.f_bsize;

	return 0;
}
