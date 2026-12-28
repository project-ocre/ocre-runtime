/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>

#include <ocre/platform/tls.h>

/* TLS_AES_128_GCM_SHA256. All the systems have it, and the hash has to be the same on both sides. */
static const unsigned char cipher_id[] = {0x13, 0x01};
static const char cipher_name[] = "TLS_AES_128_GCM_SHA256";

struct ocre_platform_tls {
	SSL_CTX *context;
	SSL *ssl;
	struct ocre_platform_tls_key key; /* Of a client */
	ocre_platform_tls_find_t find;
	void *arg;
};

/* OpenSSL takes a key as if it was from an earlier connection */
static SSL_SESSION *create_session(SSL *ssl, const struct ocre_platform_tls_key *key)
{
	SSL_SESSION *session = SSL_SESSION_new();
	const SSL_CIPHER *cipher = SSL_CIPHER_find(ssl, cipher_id);

	if (session && cipher && SSL_SESSION_set1_master_key(session, key->key, sizeof(key->key)) &&
	    SSL_SESSION_set_cipher(session, cipher) && SSL_SESSION_set_protocol_version(session, TLS1_3_VERSION)) {
		return session;
	}

	SSL_SESSION_free(session);

	return NULL;
}

/* Server: get the key of this client */
static int find_session(SSL *ssl, const unsigned char *identity, size_t len, SSL_SESSION **session)
{
	char name[OCRE_PLATFORM_TLS_NAME_MAX + 1] = {0};
	struct ocre_platform_tls_key key = {0};
	const struct ocre_platform_tls *tls = SSL_get_app_data(ssl);

	*session = NULL;

	/* If there is no such key, use any other one. So nobody can find out which names there are. */

	const bool valid = len <= OCRE_PLATFORM_TLS_NAME_MAX && !memchr(identity, '\0', len);

	if (valid) {
		memcpy(name, identity, len);
	}

	if ((!valid || tls->find(tls->arg, name, &key)) && RAND_bytes(key.key, sizeof(key.key)) != 1) {
		return 0;
	}

	*session = create_session(ssl, &key);
	OPENSSL_cleanse(&key, sizeof(key));

	return *session != NULL;
}

/* Client: get our key */
static int use_session(SSL *ssl, const EVP_MD *hash, const unsigned char **name, size_t *len, SSL_SESSION **session)
{
	const struct ocre_platform_tls *tls = SSL_get_app_data(ssl);

	(void)hash;

	*name = (const unsigned char *)tls->key.name;
	*len = strlen(tls->key.name);
	*session = create_session(ssl, &tls->key);

	return *session != NULL;
}

struct ocre_platform_tls *ocre_platform_tls_open(int socket, const struct ocre_platform_tls_key *key,
						 ocre_platform_tls_find_t find, void *arg)
{
	struct ocre_platform_tls *tls = calloc(1, sizeof(struct ocre_platform_tls));

	if (!tls) {
		return NULL;
	}

	tls->find = find;
	tls->arg = arg;
	tls->context = SSL_CTX_new(key ? TLS_client_method() : TLS_server_method());

	if (!tls->context || !SSL_CTX_set_min_proto_version(tls->context, TLS1_3_VERSION) ||
	    !SSL_CTX_set_max_proto_version(tls->context, TLS1_3_VERSION) ||
	    !SSL_CTX_set_ciphersuites(tls->context, cipher_name) || !SSL_CTX_set_num_tickets(tls->context, 0)) {
		goto error;
	}

	/* Each connection needs the key. No early data, because somebody could send it again. This is the default. */

	SSL_CTX_set_session_cache_mode(tls->context, SSL_SESS_CACHE_OFF);
	SSL_CTX_set_options(tls->context, SSL_OP_NO_TICKET);
	SSL_CTX_set_mode(tls->context, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER |
					       SSL_MODE_RELEASE_BUFFERS);

	if (key) {
		tls->key = *key;
		SSL_CTX_set_psk_use_session_callback(tls->context, use_session);

		/* The only proof of who the server is, is that it has the key. Without the key, there is no connection.
		 */

		SSL_CTX_set_verify(tls->context, SSL_VERIFY_PEER, NULL);
	} else {
		SSL_CTX_set_psk_find_session_callback(tls->context, find_session);
	}

	tls->ssl = SSL_new(tls->context);

	if (!tls->ssl || !SSL_set_app_data(tls->ssl, tls) || !SSL_set_fd(tls->ssl, socket)) {
		goto error;
	}

	if (key) {
		SSL_set_connect_state(tls->ssl);
	} else {
		SSL_set_accept_state(tls->ssl);
	}

	return tls;

error:
	ocre_platform_tls_close(tls);
	ERR_clear_error();

	return NULL;
}

/* Why the handshake failed. The first error is the reason, and the others come from it. */
static enum ocre_platform_tls_status get_reason(void)
{
	const unsigned long error = ERR_peek_error();

	if (ERR_GET_LIB(error) != ERR_LIB_SSL) {
		return OCRE_PLATFORM_TLS_FAILED;
	}

	switch (ERR_GET_REASON(error)) {
		case SSL_R_BINDER_DOES_NOT_VERIFY:
		case SSL_R_SSLV3_ALERT_ILLEGAL_PARAMETER:
		case SSL_R_TLSV1_ALERT_DECRYPT_ERROR:
			return OCRE_PLATFORM_TLS_REFUSED;
		case SSL_R_WRONG_VERSION_NUMBER:
		case SSL_R_HTTP_REQUEST:
		case SSL_R_UNEXPECTED_MESSAGE:
			return OCRE_PLATFORM_TLS_NO_TLS;
		default:
			return OCRE_PLATFORM_TLS_FAILED;
	}
}

enum ocre_platform_tls_status ocre_platform_tls_handshake(struct ocre_platform_tls *tls)
{
	ERR_clear_error();

	const int rc = SSL_do_handshake(tls->ssl);

	if (rc == 1) {
		/* This is always the case. If it is not, somebody has changed the settings. */

		return SSL_session_reused(tls->ssl) ? OCRE_PLATFORM_TLS_READY : OCRE_PLATFORM_TLS_FAILED;
	}

	switch (SSL_get_error(tls->ssl, rc)) {
		case SSL_ERROR_WANT_READ:
			return OCRE_PLATFORM_TLS_WANT_READ;
		case SSL_ERROR_WANT_WRITE:
			return OCRE_PLATFORM_TLS_WANT_WRITE;
		default:
			break;
	}

	const enum ocre_platform_tls_status reason = get_reason();

	ERR_clear_error();

	return reason;
}

/* Tell it as the functions for sockets do. Returns 0 at the end of the connection. */
static ssize_t get_error(const struct ocre_platform_tls *tls, int rc)
{
	const int saved_errno = errno;
	const int error = SSL_get_error(tls->ssl, rc);
	const bool is_end =
		error == SSL_ERROR_ZERO_RETURN ||
		(error == SSL_ERROR_SSL && ERR_GET_REASON(ERR_peek_error()) == SSL_R_UNEXPECTED_EOF_WHILE_READING);

	ERR_clear_error();

	if (is_end) {
		/* The end of our messages is a part of them. So it is no problem if the other side was closed without
		 * the message of TLS for it.
		 */

		return 0;
	}

	if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
		errno = EAGAIN;
	} else {
		errno = error == SSL_ERROR_SYSCALL && saved_errno ? saved_errno : EPROTO;
	}

	return -1;
}

ssize_t ocre_platform_tls_receive(struct ocre_platform_tls *tls, void *data, size_t size)
{
	ERR_clear_error();
	errno = 0;

	const int rc = SSL_read(tls->ssl, data, size > INT_MAX ? INT_MAX : (int)size);

	return rc > 0 ? rc : get_error(tls, rc);
}

ssize_t ocre_platform_tls_send(struct ocre_platform_tls *tls, const void *data, size_t len)
{
	ERR_clear_error();
	errno = 0;

	const int rc = SSL_write(tls->ssl, data, len > INT_MAX ? INT_MAX : (int)len);

	if (rc > 0) {
		return rc;
	}

	/* As send() tells it. What the other side has sent is not interesting here. */

	if (!get_error(tls, rc) || errno == EPROTO) {
		errno = EPIPE;
	}

	return -1;
}

bool ocre_platform_tls_has_data(const struct ocre_platform_tls *tls)
{
	return SSL_pending(tls->ssl) > 0;
}

void ocre_platform_tls_shutdown(struct ocre_platform_tls *tls)
{
	ERR_clear_error();
	SSL_shutdown(tls->ssl);
	ERR_clear_error();
}

void ocre_platform_tls_close(struct ocre_platform_tls *tls)
{
	if (!tls) {
		return;
	}

	SSL_free(tls->ssl);
	SSL_CTX_free(tls->context);
	OPENSSL_cleanse(tls, sizeof(*tls));
	free(tls);
}
