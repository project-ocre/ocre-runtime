/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <sys/socket.h>

#include <zephyr/net/net_if.h>

#include <ocre/platform/socket.h>

int ocre_platform_bind_to_interface(int fd, const char *name)
{
	struct net_ifreq request = {0};
	char found[sizeof(request.ifr_name)];

	if (strlen(name) >= sizeof(request.ifr_name)) {
		return -ENODEV;
	}

	strcpy(request.ifr_name, name);

	if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &request, sizeof(request))) {
		switch (errno) {
			case ENOENT:
				return -ENODEV;
			case EOPNOTSUPP:
				/* The sockets of the computer, in the simulator */
				return -ENOTSUP;
			default:
				return -errno;
		}
	}

	/* Zephyr also accepts only the beginning of a name */

	struct net_if *interface = net_if_get_by_index(net_if_get_by_name(name));

	if (!interface || net_if_get_name(interface, found, sizeof(found)) < 0 || strcmp(found, name)) {
		return -ENODEV;
	}

	return 0;
}
