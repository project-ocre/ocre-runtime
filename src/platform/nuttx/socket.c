/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <ocre/platform/socket.h>

int ocre_platform_bind_to_interface(int fd, const char *name)
{
	(void)fd;
	(void)name;

	/* NuttX accepts SO_BINDTODEVICE for each socket, but its TCP server ignores it, and would get the connections
	 * of all the interfaces */

	return -ENOTSUP;
}

void ocre_platform_keep_alive(int fd, int idle, int interval, int count)
{
	const struct timeval idle_time = {.tv_sec = idle};
	const struct timeval interval_time = {.tv_sec = interval};
	const int on = 1;

	/* With a number, NuttX expects tenths of a second */

	setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle_time, sizeof(idle_time));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval_time, sizeof(interval_time));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &count, sizeof(count));
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
}
