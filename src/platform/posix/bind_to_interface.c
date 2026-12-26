/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <net/if.h>
#include <sys/socket.h>

#include <ocre/platform/socket.h>

int ocre_platform_bind_to_interface(int fd, const char *name)
{
	/* The kernel would cut it, and could find another one */

	if (strlen(name) >= IFNAMSIZ) {
		return -ENODEV;
	}

	return setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, name, strlen(name) + 1) ? -errno : 0;
}
