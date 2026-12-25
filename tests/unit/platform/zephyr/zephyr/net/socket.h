/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_SOCKET_H
#define FAKE_SOCKET_H

#include <poll.h>
#include <sys/socket.h>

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

/* Linux does not have TLS sockets */

int fake_socket(int family, int type, int protocol);
int fake_setsockopt(int s, int level, int option, const void *value, socklen_t len);
int fake_connect(int s, const struct sockaddr *address, socklen_t len);
ssize_t fake_recv(int s, void *data, size_t len, int flags);
int fake_poll(struct pollfd *fds, nfds_t count, int timeout);

#define socket	   fake_socket
#define setsockopt fake_setsockopt
#define connect	   fake_connect
#define recv	   fake_recv
#define poll	   fake_poll

#endif /* FAKE_SOCKET_H */
