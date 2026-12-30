/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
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

#include "../common/download.h"
#include "../common/proxy.h"

/* For a request with the longest URL that the web client accepts. The headers of the caller come to it. */
#define BUFFER_SIZE (CONFIG_WEBCLIENT_MAXFILENAME + CONFIG_WEBCLIENT_MAXHOSTNAME + 1024)

struct download {
	struct speed speed;
	int redirections;
	char server[SERVER_SIZE]; /* The current one */
	struct proxy proxy;
	char *next; /* The next URL, if it needs another proxy */
	bool https;
	bool has_length;	    /* Its answer tells it, so the web client finds out if something is missing */
	bool lost;		    /* The connection ended, and it was maybe not the server */
	const unsigned int *status; /* Of the answer that arrives now */
	const char *url;	    /* The current one */
	bool told;		    /* We only wanted to know to where the server redirects */
#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	bool prepared;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context random;
	mbedtls_x509_crt authorities;
	mbedtls_ssl_config config;
#endif
	size_t buffer_size;
	char buffer[];
};

static int write_data(char **buffer, int offset, int end, int *size, void *arg)
{
	struct download *download = arg;

	(void)size;

	if (too_slow(&download->speed, end - offset)) {
		return -ETIMEDOUT;
	}

	/* Whoever gets the data can need it: a server that does not know parts of files sends all of it, with 200 */

	if (wanted->status) {
		*wanted->status = (int)*download->status;
	}

	/* Any other answer has a text that explains it, and not the file */

	if (has_file((int)*download->status) && write_output(*buffer + offset, end - offset)) {
		return -ECANCELED;
	}

	return 0;
}

/* The web client uses the same proxy after a redirection. If the new URL needs another one, or none, begin again. For
 * https, it does not know about the proxy.
 */
static int check_proxy(struct download *download, const char *url)
{
	struct proxy proxy;
	const char *current = download->proxy.url;

	/* Without a server, it is the same one, or something that the web client refuses */

	if (strncasecmp(url, "http://", strlen("http://")) && strncasecmp(url, "https://", strlen("https://"))) {
		return 0;
	}

	if (find_proxy(&proxy, url)) {
		return -EINVAL;
	}

	const bool https = download->https || !strncasecmp(url, "https:", strlen("https:"));
	const bool same = proxy.url && current ? !https && !strcmp(proxy.url, current) : proxy.url == current;

	free_proxy(&proxy);

	if (same) {
		return 0;
	}

	download->next = strdup(url);

	return download->next ? -ECANCELED : -ENOMEM;
}

static int tell_header(const char *line)
{
	const char *colon = strchr(line, ':');

	if (!wanted->header || !colon) {
		return 0;
	}

	char *copy = strdup(line);
	if (!copy) {
		return -ENOMEM;
	}

	char *value = copy + (colon - line);

	*value++ = '\0';
	value += strspn(value, " \t");
	value[strcspn(value, "\r\n")] = '\0';
	wanted->header(wanted->arg, copy, value);
	free(copy);

	return 0;
}

/* Do not follow the redirection, but tell to where it goes. Then nobody needs the rest of the answer. */
static int keep_location(struct download *download, const char *line, bool truncated)
{
	if (truncated) {
		return -E2BIG;
	}

	char *url = malloc(strlen(download->url) + 2);
	char *location = strdup(line);
	int rc = -ENOMEM;

	if (url && location) {
		strcpy(url, download->url);
		add_missing_path(url);
		location[strcspn(location, "\r\n")] = '\0';
		rc = tell_location(url, location) ? -ENOMEM : -ECANCELED;
		download->told = rc == -ECANCELED;
	}

	free(url);
	free(location);

	return rc;
}

/* The web client calls this for each line of the header, and follows the redirections itself */

static int check_header(const char *line, bool truncated, void *arg)
{
	struct download *download = arg;
	const char location[] = "Location: ";
	const char http[] = "http:";
	const char length[] = "Content-Length: ";
	const char encoding[] = "Transfer-Encoding: ";

	if (too_slow(&download->speed, strlen(line))) {
		return -ETIMEDOUT;
	}

	/* The web client compares them in the same way. It refuses all the encodings that have no length. */

	if (!strncasecmp(line, length, strlen(length)) || !strncasecmp(line, encoding, strlen(encoding))) {
		download->has_length = true;
	}

	if (strncasecmp(line, location, strlen(location))) {
		return truncated ? 0 : tell_header(line);
	}

	if (wanted->keep_redirection) {
		return *download->status / 100 == 3 ? keep_location(download, line + strlen(location), truncated) : 0;
	}

	if (++download->redirections > OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
		fail(ERROR_REDIRECTIONS, OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
		return -ELOOP;
	}

	/* Without encryption, anybody in the network could change the image */

	if (download->https && !strncasecmp(line + strlen(location), http, strlen(http))) {
		fail(ERROR_NOT_ENCRYPTED);
		return -EPERM;
	}

	line += strlen(location);
	get_server(download->server, line);

	return truncated ? 0 : check_proxy(download, line);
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

/* The certificate of the server and its name are always verified. There must be no option to disable this. */

static int prepare_tls(struct download *download)
{
	const char *special = wanted->certificates;

	if (sizeof(ca_certificates) == 1 && !special) {
		fail("This firmware has no trusted certificates for https");
		return -1;
	}

	int rc = psa_crypto_init() == PSA_SUCCESS ? 0 : -1;

	rc = rc ? rc : mbedtls_ctr_drbg_seed(&download->random, mbedtls_entropy_func, &download->entropy, NULL, 0);
	rc = rc || sizeof(ca_certificates) == 1
		     ? rc
		     : mbedtls_x509_crt_parse(&download->authorities, ca_certificates, sizeof(ca_certificates));

	/* If one of them is not valid, the others can still be the right ones */

	if (!rc && special) {
		rc = mbedtls_x509_crt_parse(&download->authorities, (const unsigned char *)special,
					    strlen(special) + 1);
		rc = rc > 0 ? 0 : rc;
	}

	rc = rc ? rc
		: mbedtls_ssl_config_defaults(&download->config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
					      MBEDTLS_SSL_PRESET_DEFAULT);
	if (rc) {
		fail("Failed to prepare https: %d", rc);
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

static struct webclient_tls_connection *create_connection(struct download *download, int *error)
{
	/* The server before a redirection does not matter anymore */

	download->has_length = false;
	download->lost = false;

	/* Only now, because http does not need it, but can redirect to https */

	if (!download->prepared && prepare_tls(download)) {
		*error = -EIO;
		return NULL;
	}

	struct webclient_tls_connection *connection = calloc(1, sizeof(*connection));
	if (!connection) {
		*error = -ENOMEM;
		return NULL;
	}

	mbedtls_net_init(&connection->net);
	mbedtls_ssl_init(&connection->ssl);

	return connection;
}

/* If this fails, the connection still exists */
static int tls_handshake(struct download *download, struct webclient_tls_connection *connection, const char *hostname,
			 unsigned int timeout)
{
	mbedtls_ssl_conf_read_timeout(&download->config, timeout * 1000);
	mbedtls_ssl_set_bio(&connection->ssl, &connection->net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);

	int rc = mbedtls_ssl_setup(&connection->ssl, &download->config);

	/* The certificate has to be for this name */

	rc = rc ? rc : mbedtls_ssl_set_hostname(&connection->ssl, hostname);

	while (!rc && !mbedtls_ssl_is_handshake_over(&connection->ssl)) {
		rc = mbedtls_ssl_handshake(&connection->ssl);
		if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
			rc = 0;
		}
	}

	if (rc) {
		const int error = to_errno(rc);

		/* The caller has a text for the others */

		if (error != -ETIMEDOUT && error != -ENOMEM &&
		    !explain_certificate(rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED
						 ? mbedtls_ssl_get_verify_result(&connection->ssl)
						 : 0,
					 hostname)) {
			fail(ERROR_TLS " (-0x%x)", hostname, (unsigned int)-rc);
		}

		return error;
	}

	download->https = true;

	return 0;
}

static int tls_connect(void *arg, const char *hostname, const char *port, unsigned int timeout,
		       struct webclient_tls_connection **result)
{
	int error;
	struct download *download = arg;

	struct webclient_tls_connection *connection = create_connection(download, &error);
	if (!connection) {
		return error;
	}

	const struct proxy *proxy = &download->proxy;

	const int rc = mbedtls_net_connect(&connection->net, proxy->host ? proxy->host : hostname,
					   proxy->host ? proxy->port : port, MBEDTLS_NET_PROTO_TCP);
	if (rc) {
		tls_close(NULL, connection);
		return rc == MBEDTLS_ERR_NET_UNKNOWN_HOST ? -EHOSTUNREACH : -ECONNREFUSED;
	}

	/* The web client could also do this, but it is the same on Zephyr */

	if (proxy->host && ask_proxy(connection->net.fd, proxy, hostname, port)) {
		tls_close(NULL, connection);
		return -EIO;
	}

	error = tls_handshake(download, connection, hostname, timeout);
	if (error) {
		tls_close(NULL, connection);
		return error;
	}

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

/* The others are only for clients that do not block, and for proxies of the web client */
static const struct webclient_tls_ops tls_ops = {
	.connect = tls_connect,
	.send = tls_send,
	.recv = tls_recv,
	.close = tls_close,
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

/* The web client only returns an error of the system */
static void explain_error(const struct download *download, int error, int status)
{
	struct in_addr address;

	/* What we connect to */

	const char *server = download->proxy.host ? download->proxy.host : download->server;

	switch (error) {
		case ENOMEM:
			fail(ERROR_NO_MEMORY);
			break;
		case EINVAL:
			fail(ERROR_INVALID_URL);
			break;
		case ENOTSUP:
			fail(ERROR_SCHEMA);
			break;
		case E2BIG:
			fail("The URL, or a line of the answer, is too long");
			break;
		case EHOSTUNREACH:
			/* The web client uses this for an unknown name, and connect() if nobody has the address */

			if (inet_pton(AF_INET, server, &address) == 1) {
				fail(ERROR_CONNECT, server, strerror(error));
			} else {
				fail(ERROR_ADDRESS, server);
			}
			break;
		case ETIMEDOUT:
		case EINPROGRESS: /* From connect(), when the time of SO_SNDTIMEO is over */
		case EAGAIN:
			fail(ERROR_TOO_SLOW);
			break;
		case ECONNREFUSED:
		case ENETUNREACH:
			fail(ERROR_CONNECT, server, strerror(error));
			break;
		case ECONNABORTED:
		case ECONNRESET:
			fail(ERROR_ANSWER);
			break;
		case EPROTO:
			/* Also a redirection that does not say to where. Otherwise, something else is wrong. */

			if (status / 100 == 3 && !download->redirections) {
				fail(ERROR_STATUS, status);
			} else {
				fail(ERROR_ANSWER);
			}
			break;
		default:
			fail("%s", strerror(error));
			break;
	}
}

static unsigned int count_headers(void)
{
	unsigned int count = 0;

	while (wanted->headers && wanted->headers[count]) {
		count++;
	}

	return count;
}

/* The complete request has to fit into the buffer */
static size_t get_buffer_size(void)
{
	size_t size = BUFFER_SIZE;

	for (unsigned int i = 0; i < count_headers(); i++) {
		size += strlen(wanted->headers[i]) + strlen("\r\n");
	}

	return size;
}

/* Returns negative if it fails, and also if it has to go on with the next URL */
static int send_request(struct download *download, const char *url)
{
	struct webclient_context context;

	download->has_length = false;
	download->lost = false;
	download->speed = (struct speed){0};
	download->url = url;
	get_server(download->server, url);

	/* The web client does not know what comes before the name */

	if (!strstr(url, "://")) {
		fail(ERROR_INVALID_URL);
		return -1;
	}

	if (find_proxy(&download->proxy, url)) {
		return -1;
	}

	const char *headers = download->proxy.headers;
	const bool http = !strncasecmp(url, "http:", strlen("http:"));

	webclient_set_defaults(&context);

	if (download->proxy.url && http) {
		/* It adds the end of the line itself */

		download->proxy.headers[strcspn(headers, "\r")] = '\0';
		context.proxy = download->proxy.url;
		context.proxy_headers = &headers;
		context.proxy_nheaders = *headers ? 1 : 0;
	}

	/* To connect, and for each time that it waits for the server. The complete download has no limit. */

	context.timeout_sec = OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS;
	context.protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
	context.method = "GET";
	context.url = url;
	context.headers = wanted->headers;
	context.nheaders = count_headers();
	context.buffer = download->buffer;
	context.buflen = download->buffer_size;
	context.sink_callback = write_data;
	context.sink_callback_arg = download;
	download->status = &context.http_status;
	context.header_callback = check_header;
	context.header_callback_arg = download;

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	context.tls_ops = &tls_ops;
	context.tls_ctx = download;
#endif

	int rc = webclient_perform(&context);

	if (wanted->status) {
		*wanted->status = (int)context.http_status;
	}

	if (download->told) {
		rc = 0;
	} else if (download->next) {
		rc = -1;
	} else if (rc == -EPROTO && wanted->keep_redirection && context.http_status / 100 == 3) {
		/* It does not say to where, but the status is an answer too */
		rc = 0;
	} else if (rc < 0) {
		explain_error(download, -rc, context.http_status);
	} else if (context.http_status == PROXY_STATUS_LOGIN && download->proxy.url && http) {
		fail(ERROR_PROXY_LOGIN);
		rc = -1;
	} else if (context.http_status != 200 && !wanted->status) {
		fail(ERROR_STATUS, context.http_status);
		rc = -1;
	} else if (has_file((int)context.http_status) && download->lost && !download->has_length) {
		fail(ERROR_UNKNOWN_LENGTH);
		rc = -1;
	}

	free_proxy(&download->proxy);

	return rc < 0 ? -1 : 0;
}

/* Send a request for a URL as the user or a server has written it */
static int request_url(struct download *download, const char *url)
{
	char *complete = malloc(strlen(url) + 2);

	if (!complete) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	/* What is after a '#' is only for the browser */

	strcpy(complete, url);
	complete[strcspn(complete, "#")] = '\0';
	add_missing_path(complete);

	const int rc = send_request(download, complete);

	free(complete);

	return rc;
}

static int download_file(const char *url)
{
	const size_t buffer_size = get_buffer_size();
	struct download *download = calloc(1, sizeof(*download) + buffer_size);
	if (!download) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	download->buffer_size = buffer_size;

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	init_tls(download);
#endif

	int rc = request_url(download, url);

	while (download->next) {
		char *next = download->next;

		download->next = NULL;
		rc = request_url(download, next);
		free(next);
	}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	free_tls(download);
#endif

	free(download);

	return rc;
}

int ocre_platform_download(struct ocre_platform_downloads *downloads, const struct ocre_platform_request *request,
			   struct ocre_error *error)
{
	(void)downloads;

	return download_one(request, error, download_file);
}
