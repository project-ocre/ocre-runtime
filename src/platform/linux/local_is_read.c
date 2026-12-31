/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/ioctl.h>

#include <ocre/platform/local.h>

bool ocre_platform_local_is_read(int s)
{
	int left = 0;

	/* The kernel calls it SIOCOUTQ for a socket, but it is the same, and this needs no header of the kernel */

	return !ioctl(s, TIOCOUTQ, &left) && !left;
}
