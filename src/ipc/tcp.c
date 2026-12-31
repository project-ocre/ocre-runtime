/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/ipc/tcp.h>
#include <ocre/platform/socket.h>

/* Zephyr does not have it */
#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0
#endif

/* As many as ocred can serve. If there is no space, a client only tries it again after a second or more. NuttX and
 * Zephyr have their own limits, which are lower.
 */
#define LISTEN_BACKLOG	      64

/* The other side is gone if it does not answer for about 30 seconds */
#define KEEP_ALIVE_IDLE_S     15
#define KEEP_ALIVE_INTERVAL_S 5
#define KEEP_ALIVE_COUNT      3
#define SEND_TIMEOUT_MS	      30000

void ocre_ipc_tcp_prepare(int socket)
{
	const int on = 1;

	setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
	ocre_platform_keep_alive(socket, KEEP_ALIVE_IDLE_S, KEEP_ALIVE_INTERVAL_S, KEEP_ALIVE_COUNT);

	/* The system does not ask while there is something that the other side did not confirm. This is for that case.
	 * NuttX and Zephyr do not have it, and end the connection after they have sent the same several times.
	 */

#ifdef TCP_USER_TIMEOUT
	const unsigned int timeout = SEND_TIMEOUT_MS;

	setsockopt(socket, IPPROTO_TCP, TCP_USER_TIMEOUT, &timeout, sizeof(timeout));
#endif
}

int ocre_ipc_tcp_listen(struct ocre_ipc_address *address, struct ocre_error *error)
{
	const int on = 1;
	struct sockaddr_storage actual = {0};
	socklen_t len = sizeof(actual);

	struct addrinfo *info = ocre_ipc_address_resolve(address, AI_PASSIVE, error);
	if (!info) {
		return -1;
	}

	const int s = socket(info->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (s >= 0) {
		/* After a restart, old connections can still be there. And [::] is only for IPv6, on all the systems.
		 */

		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

		if (info->ai_family == AF_INET6) {
			setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));
		}
	}

	if (s < 0 || bind(s, info->ai_addr, info->ai_addrlen) || listen(s, LISTEN_BACKLOG) ||
	    fcntl(s, F_SETFL, O_NONBLOCK) || getsockname(s, (struct sockaddr *)&actual, &len)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to listen on port %s of '%s': %s", address->port,
			       address->host, strerror(errno));
		freeaddrinfo(info);

		if (s >= 0) {
			close(s);
		}

		return -1;
	}

	freeaddrinfo(info);

	snprintf(address->port, sizeof(address->port), "%u",
		 ntohs(actual.ss_family == AF_INET6 ? ((struct sockaddr_in6 *)&actual)->sin6_port
						    : ((struct sockaddr_in *)&actual)->sin_port));

	return s;
}
