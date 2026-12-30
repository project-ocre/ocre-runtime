/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mbedtls/x509_crt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>

#include "fake_http.h"
#include "fake_tls.h"

#undef socket
#undef setsockopt
#undef connect
#undef recv
#undef poll

struct fake_tls fake_tls;

static struct zsock_tls_cert_verify_cb callback;

/* The connection of the TLS socket, if it is another kind of socket */
static int tunnel = -1;
static const struct fd_op_vtable *tunnel_functions;

static bool is_tls(int protocol)
{
	return protocol == IPPROTO_TLS_1_2 || protocol == IPPROTO_TLS_1_3;
}

void *zvfs_get_fd_obj_and_vtable(int fd, const struct fd_op_vtable **vtable, void *lock)
{
	static struct socket_op_vtable functions;

	(void)lock;

	*vtable = &functions.fd_vtable;

	return &fake_tls + (fd >= 0 ? 0 : 1);
}

void zvfs_finalize_typed_fd(int fd, void *obj, const struct fd_op_vtable *vtable, uint32_t mode)
{
	if (obj != &fake_tls || mode != ZVFS_MODE_IFSOCK) {
		abort();
	}

	tunnel = fd;
	tunnel_functions = vtable;
}

int tls_credential_add(sec_tag_t tag, enum tls_credential_type type, const void *cred, size_t credlen)
{
	(void)type;

	if (tag == CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG + 1) {
		/* As in Zephyr, the end of the text belongs to it */

		if (credlen != strlen(cred) + 1) {
			abort();
		}

		/* The next address of the same server */

		if (fake_tls.special) {
			return -EEXIST;
		}

		fake_tls.special = cred;
		fake_tls.last_special = cred;

		return 0;
	}

	if (fake_tls.certificates) {
		return -EEXIST;
	}

	fake_tls.tag = tag;
	fake_tls.certificates = cred;
	fake_tls.certificates_len = credlen;

	return 0;
}

int tls_credential_delete(sec_tag_t tag, enum tls_credential_type type)
{
	(void)type;

	if (tag != CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG + 1 || !fake_tls.special) {
		return -ENOENT;
	}

	fake_tls.special = NULL;

	return 0;
}

/* As in Zephyr, there must be something for each tag */
static int set_tags(const sec_tag_t *tags, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		if (tags[i] == CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG + 1
			    ? !fake_tls.special
			    : !fake_tls.certificates || fake_tls.tag != tags[i]) {
			errno = ENOENT;
			return -1;
		}
	}

	fake_tls.tags = (int)count;

	return 0;
}

int fake_socket(int family, int type, int protocol)
{
	fake_tls.protocol = protocol;
	fake_tls.verify = -1;
	fake_tls.has_timeout = false;
	fake_tls.has_send_timeout = false;
	fake_tls.hostname[0] = '\0';
	callback = (struct zsock_tls_cert_verify_cb){0};
	tunnel = -1;

	/* As in Zephyr: a TLS socket is not of this kind, but it asks for a normal one */

	if (fake_socket_kind.is_supported(family, type, protocol)) {
		abort();
	}

	if (is_tls(protocol) && fake_socket_kind.is_supported(family, type, IPPROTO_TCP)) {
		fake_tls.tunnels++;

		return fake_socket_kind.create(family, type, IPPROTO_TCP);
	}

	return socket(family, type, 0);
}

int fake_setsockopt(int s, int level, int option, const void *value, socklen_t len)
{
	if (level == SOL_SOCKET) {
		fake_tls.has_timeout |= option == SO_RCVTIMEO;
		fake_tls.has_send_timeout |= option == SO_SNDTIMEO;
		fake_tls.discarded += option == SO_LINGER;

		return setsockopt(s, level, option, value, len);
	}

	if (level != SOL_TLS || !is_tls(fake_tls.protocol)) {
		errno = ENOPROTOOPT;
		return -1;
	}

	switch (option) {
		case TLS_SEC_TAG_LIST:
			return set_tags(value, len / sizeof(sec_tag_t));
		case TLS_PEER_VERIFY:
			fake_tls.verify = *(const int *)value;
			return 0;
		case TLS_HOSTNAME:
			snprintf(fake_tls.hostname, sizeof(fake_tls.hostname), "%s", (const char *)value);
			return 0;
		case TLS_CERT_VERIFY_CALLBACK:
			callback = *(const struct zsock_tls_cert_verify_cb *)value;
			return 0;
		default:
			errno = ENOPROTOOPT;
			return -1;
	}
}

int fake_connect(int s, const struct sockaddr *address, socklen_t len)
{
	uint32_t problems = fake_tls.problems;

	/* The kernel would accept a second connect() only once */

	int rc = s == tunnel ? ((const struct socket_op_vtable *)tunnel_functions)->connect(&fake_tls, address, len)
			     : connect(s, address, len);
	if (rc || !is_tls(fake_tls.protocol)) {
		return rc;
	}

	if (fake_tls.error) {
		errno = fake_tls.error;
		return -1;
	}

	/* Once for each certificate. The callback can change what is wrong. */

	if (callback.cb) {
		uint32_t authority = 0;
		int (*verify)(void *, mbedtls_x509_crt *, int, uint32_t *) = callback.cb;

		if (verify(callback.ctx, NULL, 1, &authority) || verify(callback.ctx, NULL, 0, &problems)) {
			errno = ECONNABORTED;
			return -1;
		}
	}

	if (problems) {
		errno = ECONNABORTED;
		return -1;
	}

	fake_tls.handshakes++;

	return 0;
}

/* With TLS, it only waits */
ssize_t fake_recv(int s, void *data, size_t len, int flags)
{
	if (!is_tls(fake_tls.protocol)) {
		return recv(s, data, len, flags);
	}

	fake_tls.waits++;

	/* Without a timeout, this could wait forever. And there is no data that can be lost here. */

	if (len || !fake_tls.has_timeout) {
		abort();
	}

	if (fake_tls.receive_error) {
		errno = fake_tls.receive_error;
		return -1;
	}

	return 0;
}

int fake_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	const bool closed = fake_tls.closed_after && fake_tls.waits >= fake_tls.closed_after;

	if (!is_tls(fake_tls.protocol)) {
		return __wrap_poll(fds, count, timeout);
	}

	/* In Zephyr, this would use all the processor */

	if (count != 1 || timeout) {
		abort();
	}

	fds->revents = closed ? 0 : fds->events;

	return !closed;
}
