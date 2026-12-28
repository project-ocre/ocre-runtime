/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Encryption with Mbed TLS, for NuttX and Zephyr. It only has what a server needs, because there are no clients for a
 * TCP address on these systems.
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include <mbedtls/build_info.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <psa/crypto.h>

#include <ocre/platform/tls.h>

/* The same as on Linux. The hash has to be the same on both sides. */
static const int ciphers[] = {MBEDTLS_TLS1_3_AES_128_GCM_SHA256, 0};

struct ocre_platform_tls {
	int socket;
	ocre_platform_tls_find_t find;
	void *arg;
	size_t unsent; /* Length of the data that is encrypted, but not sent */
	mbedtls_ssl_config config;
	mbedtls_ssl_context ssl;
};

static int send_data(void *arg, const unsigned char *data, size_t len)
{
	const struct ocre_platform_tls *tls = arg;
	const ssize_t n = send(tls->socket, data, len, MSG_DONTWAIT);

	return n >= 0				   ? (int)n
	       : errno == EAGAIN || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE
						   : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int receive_data(void *arg, unsigned char *data, size_t size)
{
	const struct ocre_platform_tls *tls = arg;
	const ssize_t n = recv(tls->socket, data, size, MSG_DONTWAIT);

	return n >= 0				   ? (int)n
	       : errno == EAGAIN || errno == EINTR ? MBEDTLS_ERR_SSL_WANT_READ
						   : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int find_key(void *arg, mbedtls_ssl_context *ssl, const unsigned char *identity, size_t len)
{
	char name[OCRE_PLATFORM_TLS_NAME_MAX + 1] = {0};
	struct ocre_platform_tls_key key = {0};
	const struct ocre_platform_tls *tls = arg;

	/* If there is no such key, use any other one. So nobody can find out which names there are. */

	const bool valid = len <= OCRE_PLATFORM_TLS_NAME_MAX && !memchr(identity, '\0', len);

	if (valid) {
		memcpy(name, identity, len);
	}

	int rc = 0;

	if (!valid || tls->find(tls->arg, name, &key)) {
		rc = psa_generate_random(key.key, sizeof(key.key)) == PSA_SUCCESS ? 0 : -1;
	}

	rc = rc ? rc : mbedtls_ssl_set_hs_psk(ssl, key.key, sizeof(key.key));
	mbedtls_platform_zeroize(&key, sizeof(key));

	return rc;
}

#if MBEDTLS_VERSION_NUMBER < 0x04000000

/* TLS 1.3 gets its random numbers there anyway. Newer versions do not need this. */
static int get_random(void *arg, unsigned char *data, size_t len)
{
	(void)arg;

	return psa_generate_random(data, len) == PSA_SUCCESS ? 0 : -1;
}

#endif

struct ocre_platform_tls *ocre_platform_tls_open(int socket, const struct ocre_platform_tls_key *key,
						 ocre_platform_tls_find_t find, void *arg)
{
	struct ocre_platform_tls *tls = key ? NULL : calloc(1, sizeof(*tls));

	if (!tls) {
		return NULL;
	}

	tls->socket = socket;
	tls->find = find;
	tls->arg = arg;
	mbedtls_ssl_config_init(&tls->config);
	mbedtls_ssl_init(&tls->ssl);

	if (psa_crypto_init() != PSA_SUCCESS ||
	    mbedtls_ssl_config_defaults(&tls->config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
					MBEDTLS_SSL_PRESET_DEFAULT)) {
		ocre_platform_tls_close(tls);
		return NULL;
	}

#if MBEDTLS_VERSION_NUMBER < 0x04000000
	mbedtls_ssl_conf_rng(&tls->config, get_random, NULL);
#endif

	mbedtls_ssl_conf_min_tls_version(&tls->config, MBEDTLS_SSL_VERSION_TLS1_3);
	mbedtls_ssl_conf_max_tls_version(&tls->config, MBEDTLS_SSL_VERSION_TLS1_3);
	mbedtls_ssl_conf_tls13_key_exchange_modes(&tls->config, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL);
	mbedtls_ssl_conf_ciphersuites(&tls->config, ciphers);
	mbedtls_ssl_conf_psk_cb(&tls->config, find_key, tls);

	/* Each connection needs the key */

#ifdef MBEDTLS_SSL_SESSION_TICKETS
	mbedtls_ssl_conf_new_session_tickets(&tls->config, 0);
#endif

	if (mbedtls_ssl_setup(&tls->ssl, &tls->config)) {
		ocre_platform_tls_close(tls);
		return NULL;
	}

	mbedtls_ssl_set_bio(&tls->ssl, tls, send_data, receive_data, NULL);

	return tls;
}

enum ocre_platform_tls_status ocre_platform_tls_handshake(struct ocre_platform_tls *tls)
{
	switch (mbedtls_ssl_handshake(&tls->ssl)) {
		case 0:
			return OCRE_PLATFORM_TLS_READY;
		case MBEDTLS_ERR_SSL_WANT_READ:
			return OCRE_PLATFORM_TLS_WANT_READ;
		case MBEDTLS_ERR_SSL_WANT_WRITE:
			return OCRE_PLATFORM_TLS_WANT_WRITE;
		case MBEDTLS_ERR_SSL_HANDSHAKE_FAILURE:
			return OCRE_PLATFORM_TLS_REFUSED;
		case MBEDTLS_ERR_SSL_INVALID_RECORD:
			return OCRE_PLATFORM_TLS_NO_TLS;
		default:
			return OCRE_PLATFORM_TLS_FAILED;
	}
}

ssize_t ocre_platform_tls_receive(struct ocre_platform_tls *tls, void *data, size_t size)
{
	const int rc = mbedtls_ssl_read(&tls->ssl, data, size);

	if (rc >= 0) {
		return rc;
	}

	/* The end of our messages is a part of them. So it is no problem if the other side was closed without the
	 * message of TLS for it.
	 */

	if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || rc == MBEDTLS_ERR_SSL_CONN_EOF) {
		return 0;
	}

	errno = rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE ? EAGAIN : EPROTO;

	return -1;
}

ssize_t ocre_platform_tls_send(struct ocre_platform_tls *tls, const void *data, size_t len)
{
	/* After WANT_WRITE, it does not look at the data again, and returns the length of this call. So it has to be
	 * the one of the first call, also if there is more now.
	 */

	const size_t size = tls->unsent ? tls->unsent : len;
	const int rc = mbedtls_ssl_write(&tls->ssl, data, size);

	if (rc >= 0) {
		tls->unsent = 0;
		return rc;
	}

	if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
		tls->unsent = size;
		errno = EAGAIN;
	} else {
		errno = EPIPE;
	}

	return -1;
}

bool ocre_platform_tls_has_data(const struct ocre_platform_tls *tls)
{
	return mbedtls_ssl_get_bytes_avail(&tls->ssl) > 0;
}

void ocre_platform_tls_shutdown(struct ocre_platform_tls *tls)
{
	mbedtls_ssl_close_notify(&tls->ssl);
}

void ocre_platform_tls_close(struct ocre_platform_tls *tls)
{
	if (!tls) {
		return;
	}

	/* This also removes the keys from the memory */

	mbedtls_ssl_free(&tls->ssl);
	mbedtls_ssl_config_free(&tls->config);
	free(tls);
}
