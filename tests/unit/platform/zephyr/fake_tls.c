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
#include <time.h>

#include <mbedtls/x509_crt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>

#include "fake_tls.h"

#undef socket
#undef setsockopt
#undef connect
#undef recv
#undef poll

struct fake_tls fake_tls;

static struct zsock_tls_cert_verify_cb callback;

int tls_credential_add(sec_tag_t tag, enum tls_credential_type type, const void *cred, size_t credlen)
{
	(void)type;

	if (fake_tls.certificates) {
		return -EEXIST;
	}

	fake_tls.tag = tag;
	fake_tls.certificates = cred;
	fake_tls.certificates_len = credlen;

	return 0;
}

int fake_socket(int family, int type, int protocol)
{
	fake_tls.protocol = protocol;
	fake_tls.verify = -1;
	fake_tls.has_timeout = false;
	fake_tls.hostname[0] = '\0';
	callback = (struct zsock_tls_cert_verify_cb){0};

	return socket(family, type, 0);
}

int fake_setsockopt(int s, int level, int option, const void *value, socklen_t len)
{
	if (level == SOL_SOCKET) {
		fake_tls.has_timeout |= option == SO_RCVTIMEO;
		fake_tls.discarded += option == SO_LINGER;

		return setsockopt(s, level, option, value, len);
	}

	if (level != SOL_TLS || (fake_tls.protocol != IPPROTO_TLS_1_2 && fake_tls.protocol != IPPROTO_TLS_1_3)) {
		errno = ENOPROTOOPT;
		return -1;
	}

	switch (option) {
		case TLS_SEC_TAG_LIST:
			if (!fake_tls.certificates || fake_tls.tag != *(const sec_tag_t *)value) {
				errno = ENOENT;
				return -1;
			}
			return 0;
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

	int rc = connect(s, address, len);
	if (rc || (fake_tls.protocol != IPPROTO_TLS_1_2 && fake_tls.protocol != IPPROTO_TLS_1_3)) {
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

/* It only waits */
ssize_t fake_recv(int s, void *data, size_t len, int flags)
{
	(void)s;
	(void)data;
	(void)flags;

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

	/* In Zephyr, this would use all the processor */

	if (count != 1 || timeout) {
		abort();
	}

	fds->revents = closed ? 0 : fds->events;

	return !closed;
}

int __real_clock_gettime(clockid_t clock, struct timespec *now);

int __wrap_clock_gettime(clockid_t clock, struct timespec *now)
{
	int rc = __real_clock_gettime(clock, now);

	now->tv_sec += (time_t)fake_tls.waits * fake_tls.delay;

	return rc;
}
