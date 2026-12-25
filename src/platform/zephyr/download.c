/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>

#include <zephyr/net/http/parser_url.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/http/status.h>
#include <zephyr/sys/util.h>

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/x509_crt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#endif

#include <ocre/platform/download.h>

#if defined(CONFIG_OCRE_DOWNLOAD_HTTPS) && !defined(CONFIG_CSPRNG_ENABLED) && !defined(CONFIG_OCRE_TLS_TEST_RANDOM)
#error "CONFIG_OCRE_DOWNLOAD_HTTPS needs a source of random numbers in the hardware (zephyr,entropy in the devicetree)"
#endif

#define OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE (256)

/* For the complete answer */
#define TIMEOUT_MS			   (60 * MSEC_PER_SEC)

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME			   ".download"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

struct download {
	int fd;
	int messages;
	int sock;
	bool https;
	time_t start;
	bool complete; /* We got everything, and it is in the file */
	bool failed;
};

static void message(int fd, const char *format, ...)
{
	char text[128];
	va_list args;

	va_start(args, format);
	int len = vsnprintf(text, sizeof(text), format, args);
	va_end(args);

	if (len > 0) {
		write(fd, text, MIN(len, (int)sizeof(text) - 1));
	}
}

static int write_all(int fd, const uint8_t *data, size_t len)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written <= 0) {
			return -1;
		}

		data += written;
		len -= written;
	}

	return 0;
}

static time_t uptime(void)
{
	struct timespec now = {0};

	clock_gettime(CLOCK_MONOTONIC, &now);

	return now.tv_sec;
}

/* The HTTP client waits with poll(). If the server closes the connection without telling it with TLS, for example
 * because it crashed, then the poll() of Zephyr 4.5.1 finds that there is something to read, but that it is not data,
 * and repeats this until the timeout, without giving the processor to the threads with a lower priority. But recv()
 * works. So call this before the HTTP client waits.
 */
static int wait_for_data(const struct download *download)
{
	char nothing;
	struct pollfd pfd = {.fd = download->sock, .events = POLLIN};

	if (!download->https) {
		return 0;
	}

	if (recv(download->sock, &nothing, 0, 0) < 0) {
		message(download->messages, "Failed to receive: errno=%d\n", errno);
		return -1;
	}

	if (poll(&pfd, 1, 0) <= 0) {
		message(download->messages, "The server closed the connection\n");
		return -1;
	}

	if (uptime() - download->start > TIMEOUT_MS / MSEC_PER_SEC) {
		message(download->messages, "The download takes too long\n");
		return -1;
	}

	return 0;
}

/* There is nothing more to send, but it is called just before the HTTP client waits for the first time */
static int request_sent_cb(int sock, struct http_request *req, void *user_data)
{
	(void)sock;
	(void)req;

	return wait_for_data(user_data);
}

/* The HTTP client ignores the result if this is the last part of the response, so also remember it */
static int response_cb(struct http_response *rsp, enum http_final_call final_data, void *user_data)
{
	struct download *download = user_data;

	if (download->failed) {
		return -1;
	}

	if (rsp->http_status_code != HTTP_200_OK) {
		message(download->messages, "Got invalid HTTP status code %d\n", rsp->http_status_code);
		download->failed = true;
		return -1;
	}

	if (rsp->body_frag_start && write_all(download->fd, rsp->body_frag_start, rsp->body_frag_len)) {
		message(download->messages, "Failed to write file: errno=%d\n", errno);
		download->failed = true;
		return -1;
	}

	download->complete = final_data == HTTP_DATA_FINAL;

	return download->complete ? 0 : wait_for_data(download);
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
/* A string in the PEM format. It is empty if the build has no certificates. */
static const unsigned char ca_certificates[] = {
#include "ca_certificates.inc"
};

/* After the handshake, Zephyr only tells that it failed. So remember why. This does not accept anything: the flags stay
 * as they are.
 */
static int verify_cb(void *arg, mbedtls_x509_crt *certificate, int depth, uint32_t *flags)
{
	uint32_t *problems = arg;

	(void)certificate;
	(void)depth;

	*problems |= *flags;

	return 0;
}

/* The certificate of the server and its name are always verified. There must be no option to disable this. */
static int configure_tls(int sock, const char *hostname, uint32_t *problems, int messages)
{
	const sec_tag_t tags[] = {CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG};
	const int verify = TLS_PEER_VERIFY_REQUIRED;
	const struct zsock_tls_cert_verify_cb callback = {.cb = verify_cb, .ctx = problems};
	const struct timeval timeout = {.tv_sec = TIMEOUT_MS / MSEC_PER_SEC};

	/* If the application or the last download has already added them, this fails, and it is fine */

	if (sizeof(ca_certificates) > 1) {
		tls_credential_add(tags[0], TLS_CREDENTIAL_CA_CERTIFICATE, ca_certificates, sizeof(ca_certificates));
	}

	if (setsockopt(sock, SOL_TLS, TLS_SEC_TAG_LIST, tags, sizeof(tags))) {
		if (errno == ENOENT) {
			message(messages, "This firmware has no trusted certificates for https\n");
		} else {
			message(messages, "Failed to use the trusted certificates: errno=%d\n", errno);
		}

		return -1;
	}

	if (setsockopt(sock, SOL_TLS, TLS_PEER_VERIFY, &verify, sizeof(verify)) ||
	    setsockopt(sock, SOL_TLS, TLS_HOSTNAME, hostname, strlen(hostname) + 1) ||
	    setsockopt(sock, SOL_TLS, TLS_CERT_VERIFY_CALLBACK, &callback, sizeof(callback)) ||
	    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout))) {
		message(messages, "Failed to configure TLS: errno=%d\n", errno);
		return -1;
	}

	return 0;
}

static void explain_tls_failure(uint32_t problems, const char *hostname, int messages)
{
	const int error = errno;

	if (problems & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
		message(messages, "The certificate of the server is not trusted\n");
	} else if (problems & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
		message(messages, "The certificate of the server is not for '%.64s'\n", hostname);
	} else if (problems & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) {
		message(messages, "The certificate of the server has expired, or is not valid yet\n");
	} else if (problems) {
		message(messages, "The certificate of the server is not accepted: 0x%x\n", (unsigned int)problems);
	} else if (error == ECONNABORTED) {
		message(messages, "The TLS handshake failed. The server may need another version of TLS\n");
	} else {
		message(messages, "Failed to connect with TLS: errno=%d\n", error);
	}
}
#endif

/* Returns the socket, or -1 on error */
static int connect_server(const struct addrinfo *address, const char *hostname, bool https, int messages)
{
	int protocol = address->ai_protocol;

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	/* The socket keeps a pointer to this until it is closed. There is only one download at a time. */

	static uint32_t problems;

	problems = 0;

	if (https) {
		/* The oldest version that is allowed */

		protocol = IS_ENABLED(CONFIG_MBEDTLS_SSL_PROTO_TLS1_2) ? IPPROTO_TLS_1_2 : IPPROTO_TLS_1_3;
	}
#endif

	int sock = socket(address->ai_family, address->ai_socktype, protocol);
	if (sock < 0) {
		message(messages, "Error %d on socket(), errno: %d\n", sock, errno);
		return -1;
	}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	if (https && configure_tls(sock, hostname, &problems, messages)) {
		close(sock);
		return -1;
	}
#endif

	/* With TLS, this is also the handshake */

	int rc = connect(sock, address->ai_addr, address->ai_addrlen);
	if (rc < 0) {
#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
		if (https) {
			explain_tls_failure(problems, hostname, messages);
			close(sock);
			return -1;
		}
#endif
		message(messages, "Error %d on connect(), errno: %d\n", rc, errno);
		close(sock);
		return -1;
	}

	return sock;
}

static bool has_schema(const char *url, const struct http_parser_url *parsed, const char *schema)
{
	return parsed->field_data[UF_SCHEMA].len == strlen(schema) &&
	       !strncasecmp(url + parsed->field_data[UF_SCHEMA].off, schema, strlen(schema));
}

static int download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;
	int fd = -1;
	int sock = -1;
	char *hostname = NULL;
	struct addrinfo *res = NULL;
	char *response = NULL;

	/* Parse URL */

	struct http_parser_url parsed_url;
	http_parser_url_init(&parsed_url);
	http_parser_parse_url(url, strlen(url), 0, &parsed_url);

	if (!(parsed_url.field_set & (1 << UF_SCHEMA))) {
		message(messages, "Missing URL schema. Use 'http:// in URL\n");
		goto finish;
	}

	if (!(parsed_url.field_set & (1 << UF_PATH))) {
		message(messages, "Missing URL path. Use 'http://<url>/<path> in URL\n");
		goto finish;
	}

	char port_str[6];

	const bool https = has_schema(url, &parsed_url, "https");

	if (https && !IS_ENABLED(CONFIG_OCRE_DOWNLOAD_HTTPS)) {
		message(messages, "https is not enabled in this firmware\n");
		goto finish;
	}

	if (https) {
		strcpy(port_str, "443");
	} else if (has_schema(url, &parsed_url, "http")) {
		strcpy(port_str, "80");
	} else {
		message(messages, "Unsupported URL schema: '%s'\n", url + parsed_url.field_data[UF_SCHEMA].off);
		goto finish;
	}

	if (parsed_url.field_set & (1 << UF_PORT)) {
		if (parsed_url.field_data[UF_PORT].len >= sizeof(port_str)) {
			message(messages, "Invalid port in URL\n");
			goto finish;
		}

		memcpy(port_str, url + parsed_url.field_data[UF_PORT].off, parsed_url.field_data[UF_PORT].len);
		port_str[parsed_url.field_data[UF_PORT].len] = '\0';
	}

	if (!(parsed_url.field_set & (1 << UF_HOST))) {
		message(messages, "Missing URL host. Use 'http://<url> in URL\n");
		goto finish;
	}

	response = malloc(OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE);
	if (!response) {
		message(messages, "Failed to allocate memory for response buffer\n");
		goto finish;
	}

	/* Resolve hostname */

	hostname = malloc(parsed_url.field_data[UF_HOST].len + 1);
	if (!hostname) {
		message(messages, "Failed to allocate memory for hostname\n");
		goto finish;
	}

	memcpy(hostname, url + parsed_url.field_data[UF_HOST].off, parsed_url.field_data[UF_HOST].len);
	hostname[parsed_url.field_data[UF_HOST].len] = '\0';

	static struct addrinfo hints;
	int st;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	st = getaddrinfo(hostname, port_str, &hints, &res);

	if (st != 0) {
		message(messages, "Unable to resolve address: %s\n", hostname);
		goto finish;
	}

	/* Create file */

	fd = open(filepath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (fd < 0) {
		message(messages, "Failed to create file '%s'\n", filepath);
		goto finish;
	}

	/* Connection */

	sock = connect_server(res, hostname, https, messages);
	if (sock < 0) {
		goto finish;
	}

	/* HTTP Request */

	struct http_request req;

	memset(&req, 0, sizeof(req));

	req.method = HTTP_GET;
	req.url = url + parsed_url.field_data[UF_PATH].off;
	req.host = hostname;
	req.protocol = "HTTP/1.1";
	req.response = response_cb;
	req.recv_buf = (uint8_t *)response;
	req.recv_buf_len = OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE;
	req.payload_cb = request_sent_cb;

	struct download download = {.fd = fd, .messages = messages, .sock = sock, .https = https, .start = uptime()};

	st = http_client_req(sock, &req, TIMEOUT_MS, &download);
	if (st < 0) {
		message(messages, "HTTP Client error %d\n", st);
		goto finish;
	}

	if (download.failed || !download.complete) {
		goto finish;
	}

	rc = 0;

finish:

	/* This writes what is still in the buffers, so it can fail too */

	if (fd >= 0 && close(fd) && !rc) {
		message(messages, "Failed to write file: errno=%d\n", errno);
		rc = -1;
	}

	if (sock >= 0) {
		close(sock);
	}

	if (rc) {
		unlink(filepath);
	}

	if (res) {
		freeaddrinfo(res);
	}

	free(hostname);

	free(response);

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		message(messages, "Another download is still running\n");
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	const size_t directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		message(messages, "Failed to allocate memory for the path of the file\n");
		goto finish;
	}

	memcpy(temporary, filepath, directory_len);
	strcpy(temporary + directory_len, TEMPORARY_NAME);

	/* The final name only exists after the download is complete */

	rc = download_file(url, temporary, messages);
	if (!rc && rename(temporary, filepath)) {
		message(messages, "Failed to create file '%s'\n", filepath);
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	pthread_mutex_unlock(&mutex);

	return rc;
}
