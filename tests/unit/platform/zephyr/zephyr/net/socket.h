/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_SOCKET_H
#define FAKE_SOCKET_H

#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <sys/socket.h>

#include <zephyr/sys/fdtable.h>

/* The part of the interface of Zephyr that we use */

#define IPPROTO_TLS_1_2		 257
#define IPPROTO_TLS_1_3		 258

#define SOL_TLS			 282
#define TLS_SEC_TAG_LIST	 1
#define TLS_HOSTNAME		 2
#define TLS_PEER_VERIFY		 5
#define TLS_CERT_VERIFY_CALLBACK 20
#define TLS_PEER_VERIFY_REQUIRED 2

struct zsock_tls_cert_verify_cb {
	void *cb;
	void *ctx;
};

#define NET_AF_UNSPEC AF_UNSPEC
#define net_sockaddr  sockaddr

typedef socklen_t net_socklen_t;

struct socket_op_vtable {
	struct fd_op_vtable fd_vtable;
	int (*connect)(void *obj, const struct net_sockaddr *address, net_socklen_t len);
};

/* Another kind of sockets. There is only one. */

struct fake_socket_kind {
	bool (*is_supported)(int family, int type, int protocol);
	int (*create)(int family, int type, int protocol);
};

extern const struct fake_socket_kind fake_socket_kind;

#define NET_SOCKET_REGISTER(name, priority, family, supported, handler)                                                \
	const struct fake_socket_kind fake_socket_kind = {.is_supported = supported, .create = handler}

/* Linux does not have TLS sockets */

int fake_socket(int family, int type, int protocol);
int fake_setsockopt(int s, int level, int option, const void *value, socklen_t len);
int fake_connect(int s, const struct sockaddr *address, socklen_t len);
ssize_t fake_recv(int s, void *data, size_t len, int flags);
int fake_poll(struct pollfd *fds, nfds_t count, int timeout);

#define socket			 fake_socket
#define setsockopt		 fake_setsockopt
#define recv			 fake_recv
#define poll			 fake_poll

/* There is also a member with this name */
#define connect(s, address, len) fake_connect(s, address, len)

#endif /* FAKE_SOCKET_H */
