/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef __linux__
#define _GNU_SOURCE /* fallocate() */
#endif

#include <errno.h>
#include <fcntl.h>

#include <ocre/platform/free_space.h>

int ocre_platform_reserve_space(int fd, uint64_t size)
{
	/* Every other error only means that this cannot be done here. NuttX has this function, but it does not do
	 * anything yet. ftruncate() is not the same: on Linux it does not reserve anything, and littlefs writes zeros.
	 */

	return fallocate(fd, FALLOC_FL_KEEP_SIZE, 0, (off_t)size) && (errno == ENOSPC || errno == EDQUOT) ? -1 : 0;
}
