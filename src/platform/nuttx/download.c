/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <netutils/webclient.h>

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#endif

#include <ocre/platform/download.h>

/* The complete request has to fit, with the longest URL that the web client accepts */
#define BUFFER_SIZE    (CONFIG_WEBCLIENT_MAXFILENAME + CONFIG_WEBCLIENT_MAXHOSTNAME + 1024)

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME ".download"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

struct download {
	char buffer[BUFFER_SIZE];
	int fd;
	int messages;
	int redirections;
	bool https;	 /* The current server */
	bool has_length; /* Its answer tells it, so the web client finds out if something is missing */
	bool lost;	 /* The connection ended, and it was maybe not the server */
	bool explained;	 /* The user already knows what failed */
#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	bool prepared;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context random;
	mbedtls_x509_crt authorities;
	mbedtls_ssl_config config;
#endif
};

static int write_all(char **buffer, int offset, int end, int *size, void *arg)
{
	const struct download *download = arg;

	(void)size;

	while (offset < end) {
		ssize_t written = write(download->fd, *buffer + offset, end - offset);
		if (written < 0 && errno == EINTR) {
			continue;
		}
		if (written <= 0) {
			return written ? -errno : -EIO;
		}

		offset += written;
	}

	return 0;
}

/* The web client calls this for each line of the header, and follows the redirections itself */

static int check_header(const char *line, bool truncated, void *arg)
{
	struct download *download = arg;
	const char location[] = "Location: ";
	const char http[] = "http:";
	const char length[] = "Content-Length: ";
	const char encoding[] = "Transfer-Encoding: ";

	(void)truncated;

	/* The web client compares them in the same way. It refuses all the encodings that have no length. */

	if (!strncasecmp(line, length, strlen(length)) || !strncasecmp(line, encoding, strlen(encoding))) {
		download->has_length = true;
	}

	if (strncasecmp(line, location, strlen(location))) {
		return 0;
	}

	if (++download->redirections > OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
		dprintf(download->messages, "Too many redirections. The maximum is %d\n",
			OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
		download->explained = true;
		return -ELOOP;
	}

	/* Without encryption, anybody in the network could change the image */

	if (download->https && !strncasecmp(line + strlen(location), http, strlen(http))) {
		dprintf(download->messages, "The server redirects from https to http, which is not allowed\n");
		download->explained = true;
		return -EPERM;
	}

	return 0;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
/* A string in the PEM format. It is empty if the build has no certificates. */
static const unsigned char ca_certificates[] = {
#include "ca_certificates.inc"
};

struct webclient_tls_connection {
	mbedtls_net_context net;
	mbedtls_ssl_context ssl;
};

static int to_errno(int error)
{
	switch (error) {
		case MBEDTLS_ERR_SSL_TIMEOUT:
			return -ETIMEDOUT;
		case MBEDTLS_ERR_SSL_ALLOC_FAILED:
			return -ENOMEM;
		case MBEDTLS_ERR_NET_CONN_RESET:
		case MBEDTLS_ERR_SSL_CONN_EOF:
			return -ECONNRESET;
		default:
			return -EIO;
	}
}

static void explain_tls_failure(struct download *download, const mbedtls_ssl_context *ssl, const char *hostname,
				int error)
{
	const uint32_t problems = error == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED ? mbedtls_ssl_get_verify_result(ssl) : 0;
	const int messages = download->messages;

	if (problems & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
		dprintf(messages, "The certificate of '%.64s' is not trusted\n", hostname);
	} else if (problems & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
		dprintf(messages, "The certificate of the server is not for '%.64s'\n", hostname);
	} else if (problems & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) {
		dprintf(messages, "The certificate of '%.64s' has expired, or is not valid yet\n", hostname);
	} else if (problems) {
		dprintf(messages, "The certificate of '%.64s' is not accepted: 0x%x\n", hostname,
			(unsigned int)problems);
	} else {
		dprintf(messages, "The TLS handshake with '%.64s' failed: -0x%x\n", hostname, (unsigned int)-error);
	}

	download->explained = true;
}

/* The certificate of the server and its name are always verified. There must be no option to disable this. */

static int prepare_tls(struct download *download)
{
	if (sizeof(ca_certificates) == 1) {
		dprintf(download->messages, "This firmware has no trusted certificates for https\n");
		download->explained = true;
		return -1;
	}

	int rc = psa_crypto_init() == PSA_SUCCESS ? 0 : -1;

	rc = rc ? rc : mbedtls_ctr_drbg_seed(&download->random, mbedtls_entropy_func, &download->entropy, NULL, 0);
	rc = rc ? rc : mbedtls_x509_crt_parse(&download->authorities, ca_certificates, sizeof(ca_certificates));
	rc = rc ? rc
		: mbedtls_ssl_config_defaults(&download->config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
					      MBEDTLS_SSL_PRESET_DEFAULT);
	if (rc) {
		dprintf(download->messages, "Failed to prepare https: %d\n", rc);
		download->explained = true;
		return -1;
	}

	mbedtls_ssl_conf_authmode(&download->config, MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&download->config, &download->authorities, NULL);
	mbedtls_ssl_conf_rng(&download->config, mbedtls_ctr_drbg_random, &download->random);
	download->prepared = true;

	return 0;
}

static int tls_close(void *arg, struct webclient_tls_connection *connection)
{
	(void)arg;

	mbedtls_ssl_close_notify(&connection->ssl);
	mbedtls_ssl_free(&connection->ssl);
	mbedtls_net_free(&connection->net);
	free(connection);

	return 0;
}

static int tls_connect(void *arg, const char *hostname, const char *port, unsigned int timeout,
		       struct webclient_tls_connection **result)
{
	struct download *download = arg;

	/* The server before a redirection does not matter anymore */

	download->has_length = false;
	download->lost = false;

	/* Only now, because http does not need it, but can redirect to https */

	if (!download->prepared && prepare_tls(download)) {
		return -EIO;
	}

	struct webclient_tls_connection *connection = calloc(1, sizeof(*connection));
	if (!connection) {
		return -ENOMEM;
	}

	mbedtls_net_init(&connection->net);
	mbedtls_ssl_init(&connection->ssl);

	int rc = mbedtls_net_connect(&connection->net, hostname, port, MBEDTLS_NET_PROTO_TCP);
	if (rc) {
		tls_close(NULL, connection);
		return rc == MBEDTLS_ERR_NET_UNKNOWN_HOST ? -EHOSTUNREACH : -ECONNREFUSED;
	}

	mbedtls_ssl_conf_read_timeout(&download->config, timeout * 1000);
	mbedtls_ssl_set_bio(&connection->ssl, &connection->net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);

	rc = mbedtls_ssl_setup(&connection->ssl, &download->config);

	/* The certificate has to be for this name */

	rc = rc ? rc : mbedtls_ssl_set_hostname(&connection->ssl, hostname);

	while (!rc && !mbedtls_ssl_is_handshake_over(&connection->ssl)) {
		rc = mbedtls_ssl_handshake(&connection->ssl);
		if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
			rc = 0;
		}
	}

	if (rc) {
		explain_tls_failure(download, &connection->ssl, hostname, rc);
		tls_close(NULL, connection);
		return to_errno(rc);
	}

	download->https = true;
	*result = connection;

	return 0;
}

static ssize_t tls_send(void *arg, struct webclient_tls_connection *connection, const void *buffer, size_t size)
{
	int rc;

	(void)arg;

	do {
		rc = mbedtls_ssl_write(&connection->ssl, buffer, size);
	} while (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE);

	return rc < 0 ? to_errno(rc) : rc;
}

static ssize_t tls_recv(void *arg, struct webclient_tls_connection *connection, void *buffer, size_t size)
{
	struct download *download = arg;
	int rc;

	do {
		rc = mbedtls_ssl_read(&connection->ssl, buffer, size);
	} while (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE ||
		 rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);

	if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
		return 0;
	}

	/* Without this message, somebody else in the network could have closed the connection. Many servers do not send
	 * it, so this is only a problem if we do not know the length.
	 */

	if (!rc) {
		download->lost = true;
	}

	return rc < 0 ? to_errno(rc) : rc;
}

static int tls_get_poll_info(void *arg, struct webclient_tls_connection *connection, struct webclient_poll_info *info)
{
	/* This is only for clients that do not block */

	(void)arg;
	(void)connection;
	(void)info;

	return -ENOTSUP;
}

static const struct webclient_tls_ops tls_ops = {
	.connect = tls_connect,
	.send = tls_send,
	.recv = tls_recv,
	.close = tls_close,
	.get_poll_info = tls_get_poll_info,
};

static void init_tls(struct download *download)
{
	mbedtls_entropy_init(&download->entropy);
	mbedtls_ctr_drbg_init(&download->random);
	mbedtls_x509_crt_init(&download->authorities);
	mbedtls_ssl_config_init(&download->config);
}

static void free_tls(struct download *download)
{
	mbedtls_ssl_config_free(&download->config);
	mbedtls_x509_crt_free(&download->authorities);
	mbedtls_ctr_drbg_free(&download->random);
	mbedtls_entropy_free(&download->entropy);
}
#endif

static int download_to_fd(const char *url, int fd, int messages)
{
	struct webclient_context context;
	char reason[40] = "";

	struct download *download = calloc(1, sizeof(*download));
	if (!download) {
		dprintf(messages, "Failed to allocate memory for the download\n");
		return -1;
	}

	download->fd = fd;
	download->messages = messages;

	webclient_set_defaults(&context);
	context.protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
	context.method = "GET";
	context.url = url;
	context.buffer = download->buffer;
	context.buflen = sizeof(download->buffer);
	context.sink_callback = write_all;
	context.sink_callback_arg = download;
	context.header_callback = check_header;
	context.header_callback_arg = download;
	context.http_reason = reason;
	context.http_reason_len = sizeof(reason);

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	init_tls(download);
	context.tls_ops = &tls_ops;
	context.tls_ctx = download;
#endif

	int rc = webclient_perform(&context);

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	free_tls(download);
#endif

	const bool explained = download->explained;
	const bool incomplete = download->lost && !download->has_length;

	free(download);

	if (rc < 0) {
		if (rc == -E2BIG) {
			dprintf(messages, "Failed to download '%.64s': the URL, or a line of the answer, is too long\n",
				url);
		} else if (!explained) {
			dprintf(messages, "Failed to download '%s': %s\n", url, strerror(-rc));
		}

		return -1;
	}

	if (context.http_status != 200) {
		dprintf(messages, "Failed to download '%s': the server answered %u %s\n", url, context.http_status,
			reason);
		return -1;
	}

	if (incomplete) {
		dprintf(messages, "The server does not tell the length, so the file could be incomplete\n");
		return -1;
	}

	return 0;
}

static int download_file(const char *url, const char *path, int messages)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		dprintf(messages, "Failed to create file '%s': %s\n", path, strerror(errno));
		return -1;
	}

	int rc = download_to_fd(url, fd, messages);

	/* This writes what is still in the buffers, so it can fail too */

	if (close(fd) && !rc) {
		dprintf(messages, "Failed to write file '%s': %s\n", path, strerror(errno));
		rc = -1;
	}

	if (rc) {
		unlink(path);
	}

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		dprintf(messages, "Another download is still running\n");
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	const int directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		dprintf(messages, "Failed to allocate memory for the path of the file\n");
		goto finish;
	}

	sprintf(temporary, "%.*s" TEMPORARY_NAME, directory_len, filepath);

	/* The final name only exists after the download is complete */

	rc = download_file(url, temporary, messages);
	if (!rc && rename(temporary, filepath)) {
		dprintf(messages, "Failed to create file '%s': %s\n", filepath, strerror(errno));
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	pthread_mutex_unlock(&mutex);

	return rc;
}
