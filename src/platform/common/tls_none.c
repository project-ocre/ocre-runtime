/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* For a firmware without encryption, which then needs no library for it */

#include <errno.h>

#include <ocre/platform/tls.h>

struct ocre_platform_tls *ocre_platform_tls_open(int socket, const struct ocre_platform_tls_key *key,
						 ocre_platform_tls_find_t find, void *arg)
{
	(void)socket;
	(void)key;
	(void)find;
	(void)arg;

	return NULL;
}

/* So nobody can call the others */

enum ocre_platform_tls_status ocre_platform_tls_handshake(struct ocre_platform_tls *tls)
{
	(void)tls;

	return OCRE_PLATFORM_TLS_FAILED;
}

ssize_t ocre_platform_tls_receive(struct ocre_platform_tls *tls, void *data, size_t size)
{
	(void)tls;
	(void)data;
	(void)size;

	errno = ENOTSUP;

	return -1;
}

ssize_t ocre_platform_tls_send(struct ocre_platform_tls *tls, const void *data, size_t len)
{
	(void)tls;
	(void)data;
	(void)len;

	errno = ENOTSUP;

	return -1;
}

bool ocre_platform_tls_has_data(const struct ocre_platform_tls *tls)
{
	(void)tls;

	return false;
}

void ocre_platform_tls_shutdown(struct ocre_platform_tls *tls)
{
	(void)tls;
}

void ocre_platform_tls_close(struct ocre_platform_tls *tls)
{
	(void)tls;
}
