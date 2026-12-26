/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <fcntl.h>
#include <poll.h>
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
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#endif

#include <ocre/platform/download.h>

#include "../common/download.h"

#if defined(CONFIG_OCRE_DOWNLOAD_HTTPS) && !defined(CONFIG_CSPRNG_ENABLED) && !defined(CONFIG_OCRE_TLS_TEST_RANDOM)
#error "CONFIG_OCRE_DOWNLOAD_HTTPS needs a source of random numbers in the hardware (zephyr,entropy in the devicetree)"
#endif

#define OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE (256)

#define TIMEOUT_MS			   (OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS * MSEC_PER_SEC)

/* The ones of GitHub releases have about 950 characters. Other storage services also have a signature there. */
#define LOCATION_MAX_LEN		   2048

struct download {
	const char *url; /* The one of the user, for the messages */
	int fd;		 /* -1 until we need it */
	int messages;
	int redirections;

	/* The last request */
	int sock;
	bool https;
	bool headers_complete;
	bool has_length;
	bool redirected;
	bool complete; /* We got everything, and it is in the file */
	bool failed;
	struct speed speed;

	/* Its Location header, only for the redirections */
	size_t name_len; /* How much of the name of the current header is the same */
	bool in_value;
	bool in_location;
	bool too_long;
	char *location;
	size_t location_len;
};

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

/* The HTTP client waits with poll(), and its only time limit is for the complete request. A large image on a slow
 * connection needs more than any limit. So the HTTP client gets none, and this waits before it does, with a limit for
 * the next data only. Then the HTTP client finds the data, or the end of the connection, and does not wait. received is
 * what arrived since the last call.
 *
 * With TLS, recv() waits, because of poll(): if the server closes the connection without telling it with TLS, for
 * example because it crashed, then the poll() of Zephyr 4.5.1 finds that there is something to read, but that it is not
 * data, and repeats this until the timeout, without giving the processor to the threads with a lower priority.
 */
static int wait_for_data(struct download *download, size_t received)
{
	char nothing;
	struct pollfd pfd = {.fd = download->sock, .events = POLLIN};

	if (too_slow(&download->speed, received)) {
		message(download->messages, "The server is too slow\n");
		return -1;
	}

	if (!download->https) {
		if (!poll(&pfd, 1, TIMEOUT_MS)) {
			message(download->messages, "The server sent nothing for %d seconds\n",
				OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS);
			return -1;
		}

		return 0;
	}

	/* It has this limit as SO_RCVTIMEO */

	if (recv(download->sock, &nothing, 0, 0) < 0) {
		if (errno == EAGAIN) {
			message(download->messages, "The server sent nothing for %d seconds\n",
				OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS);
		} else {
			message(download->messages, "Failed to receive: errno=%d\n", errno);
		}

		return -1;
	}

	if (poll(&pfd, 1, 0) <= 0) {
		message(download->messages, "The server closed the connection\n");
		return -1;
	}

	return 0;
}

/* There is nothing more to send, but it is called just before the HTTP client waits for the first time */
static int request_sent_cb(int sock, struct http_request *req, void *user_data)
{
	(void)sock;
	(void)req;

	return wait_for_data(user_data, 0);
}

static bool is_redirection(int status)
{
	return status == HTTP_301_MOVED_PERMANENTLY || status == HTTP_302_FOUND || status == HTTP_303_SEE_OTHER ||
	       status == HTTP_307_TEMPORARY_REDIRECT || status == HTTP_308_PERMANENT_REDIRECT;
}

/* In the same way as the WebSocket client of Zephyr */
static struct download *get_download(struct http_parser *parser)
{
	return CONTAINER_OF(parser, struct http_request, internal.parser)->internal.user_data;
}

/* A name or a value can arrive in several parts */
static int header_field_cb(struct http_parser *parser, const char *at, size_t len)
{
	static const char name[] = "Location";
	struct download *download = get_download(parser);

	if (download->in_value) {
		download->in_value = false;
		download->name_len = 0;
	}

	if (download->name_len + len <= strlen(name) && !strncasecmp(at, name + download->name_len, len)) {
		download->name_len += len;
	} else {
		/* Longer than the name, so nothing that comes later can match */

		download->name_len = sizeof(name);
	}

	download->in_location = download->name_len == strlen(name);

	return 0;
}

static int header_value_cb(struct http_parser *parser, const char *at, size_t len)
{
	struct download *download = get_download(parser);

	if (!download->in_value) {
		download->in_value = true;

		/* If there are more than one, use the first, as on Linux */

		if (download->location || !is_redirection(parser->status_code)) {
			download->in_location = false;
		}
	}

	if (!download->in_location || download->too_long || download->failed) {
		return 0;
	}

	if (download->location_len + len > LOCATION_MAX_LEN) {
		download->too_long = true;
		return 0;
	}

	char *location = realloc(download->location, download->location_len + len + 1);
	if (!location) {
		message(download->messages, "Failed to allocate memory for the redirection\n");
		download->failed = true;
		return 0;
	}

	memcpy(location + download->location_len, at, len);
	download->location = location;
	download->location_len += len;
	location[download->location_len] = '\0';

	return 0;
}

static int headers_complete_cb(struct http_parser *parser)
{
	struct download *download = get_download(parser);

	download->headers_complete = true;
	download->has_length = parser->flags & (F_CONTENTLENGTH | F_CHUNKED);

	return 0;
}

/* With chunks, the HTTP client gives us each one alone, also if the next one is already in its buffer. Then there is
 * nothing to wait for: maybe the server has sent everything, and keeps the connection open.
 */
static bool has_next_chunk(const struct http_response *rsp)
{
	if (!rsp->body_frag_start) {
		return false;
	}

	/* After this chunk, there is a line with the length of the next one. The last one has the length 0. */

	const char *end = (const char *)rsp->recv_buf + rsp->data_len;
	const char *line = (const char *)rsp->body_frag_start + rsp->body_frag_len + strlen("\r\n");
	const char *line_end = line < end ? memchr(line, '\n', end - line) : NULL;

	return line_end && line_end + 1 < end && strtoul(line, NULL, 16);
}

/* The HTTP client ignores the result if this is the last part of the response, so also remember it */
static int response_cb(struct http_response *rsp, enum http_final_call final_data, void *user_data)
{
	struct download *download = user_data;

	if (download->failed) {
		return -1;
	}

	/* Everything before the body can also arrive in several parts */

	if (!download->headers_complete && final_data == HTTP_DATA_MORE) {
		return wait_for_data(download, rsp->data_len);
	}

	/* It can have a body with an explanation, which must not be in the file. So end here. */

	if (is_redirection(rsp->http_status_code)) {
		download->redirected = true;
		return -1;
	}

	if (rsp->http_status_code != HTTP_200_OK) {
		message(download->messages, "Failed to download '%.64s': the server answered with the status %d\n",
			download->url, rsp->http_status_code);
		download->failed = true;
		return -1;
	}

	/* Then only the end of the connection tells that the file is complete. But anybody in the network can close it,
	 * and the socket does not tell if it was the server.
	 */

	if (download->https && !download->has_length) {
		message(download->messages, "The server does not tell the length, so the file could be incomplete\n");
		download->failed = true;
		return -1;
	}

	if (rsp->body_frag_start && write_all(download->fd, rsp->body_frag_start, rsp->body_frag_len)) {
		message(download->messages, "Failed to write file: errno=%d\n", errno);
		download->failed = true;
		return -1;
	}

	download->complete = final_data == HTTP_DATA_FINAL;

	return download->complete || has_next_chunk(rsp) ? 0 : wait_for_data(download, rsp->data_len);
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

	if (explain_certificate(problems, hostname, messages)) {
		return;
	}

	if (error == ECONNABORTED) {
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
		message(messages, "Failed to create a socket: errno=%d\n", errno);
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
		message(messages, "Failed to connect to '%.64s': errno=%d\n", hostname, errno);
		close(sock);
		return -1;
	}

	return sock;
}

/* Connect to the first address that works. Returns the socket, or -1 on error.
 *
 * Do not ask for both families at once: if the DNS server does not answer for IPv6, getaddrinfo() of Zephyr 4.5.1
 * fails, also if it has found an IPv4 address.
 */
static int connect_name(const char *hostname, const char *port, bool https, int messages)
{
	static const int families[] = {AF_INET, AF_INET6};
	int sock = -1;
	bool found = false;

	for (size_t i = 0; i < ARRAY_SIZE(families) && sock < 0; i++) {
		const struct addrinfo hints = {.ai_family = families[i], .ai_socktype = SOCK_STREAM};
		struct addrinfo *res = NULL;

		if (getaddrinfo(hostname, port, &hints, &res)) {
			continue;
		}

		found = true;

		for (const struct addrinfo *address = res; address && sock < 0; address = address->ai_next) {
			sock = connect_server(address, hostname, https, messages);
		}

		freeaddrinfo(res);
	}

	if (!found) {
		message(messages, "Failed to find the address of '%.64s'\n", hostname);
	}

	return sock;
}

static bool has_schema(const char *url, const struct http_parser_url *parsed, const char *schema)
{
	return parsed->field_data[UF_SCHEMA].len == strlen(schema) &&
	       !strncasecmp(url + parsed->field_data[UF_SCHEMA].off, schema, strlen(schema));
}

/* A URL without a path is for the first page of the server. There must be room for one more character. */
static void add_missing_path(char *url)
{
	char *path = strstr(url, "://");

	if (path) {
		path += strlen("://");
		path += strcspn(path, "/?");

		if (*path != '/') {
			memmove(path + 1, path, strlen(path) + 1);
			*path = '/';
		}
	}
}

/* Make a complete URL from a Location header, which can leave out the parts that do not change. The current URL has at
 * least a path. Returns NULL if there is not enough memory.
 */
static char *resolve_location(const char *url, char *location)
{
	const char *host = strstr(url, "://") + strlen("://");
	const size_t root = host - url + strcspn(host, "/");
	size_t keep;

	/* This is only for the browser */

	location[strcspn(location, "#")] = '\0';

	if (location[strcspn(location, ":/?")] == ':') {
		keep = 0;
	} else if (!strncmp(location, "//", strlen("//"))) {
		keep = host - url - strlen("//");
	} else if (*location == '/') {
		keep = root;
	} else {
		keep = strcspn(url, "?#");

		if (*location != '?') {
			/* From the directory of the current file */

			while (url[keep - 1] != '/') {
				keep--;
			}

			while (*location == '.') {
				if (!strncmp(location, "./", strlen("./"))) {
					location += strlen("./");
				} else if (!strncmp(location, "../", strlen("../"))) {
					location += strlen("../");

					while (keep > root + 1 && url[--keep - 1] != '/') {
					}
				} else {
					break;
				}
			}
		}
	}

	char *result = malloc(keep + strlen(location) + 2);
	if (result) {
		memcpy(result, url, keep);
		strcpy(result + keep, location);
		add_missing_path(result);
	}

	return result;
}

/* Send one request. If this succeeds, the file is complete, or the server has redirected us. */
static int send_request(struct download *download, const char *url, const char *filepath)
{
	int rc = -1;
	int sock = -1;
	char *hostname = NULL;
	char *host = NULL;
	char *response = NULL;
	const int messages = download->messages;

	/* Parse URL */

	struct http_parser_url parsed_url;
	http_parser_url_init(&parsed_url);
	const bool invalid = http_parser_parse_url(url, strlen(url), 0, &parsed_url);

	/* The parser takes the first letters, even if nothing after them says that they are the schema */

	if (!(parsed_url.field_set & (1 << UF_SCHEMA)) ||
	    url[parsed_url.field_data[UF_SCHEMA].off + parsed_url.field_data[UF_SCHEMA].len] != ':') {
		message(messages, "Missing URL schema, such as 'http://'\n");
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
		message(messages, "Unsupported URL schema: '%.*s'\n", MIN(parsed_url.field_data[UF_SCHEMA].len, 32),
			url + parsed_url.field_data[UF_SCHEMA].off);
		goto finish;
	}

	/* Without encryption, anybody in the network could change the image */

	if (download->https && !https) {
		message(messages, "The server redirects from https to http, which is not allowed\n");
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
		message(messages, "Missing URL host\n");
		goto finish;
	}

	if (invalid || !(parsed_url.field_set & (1 << UF_PATH))) {
		message(messages, "Invalid URL: '%.64s'\n", url);
		goto finish;
	}

	response = malloc(OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE);
	if (!response) {
		message(messages, "Failed to allocate memory for response buffer\n");
		goto finish;
	}

	hostname = malloc(parsed_url.field_data[UF_HOST].len + 1);
	host = malloc(parsed_url.field_data[UF_HOST].len + strlen("[]") + 1);
	if (!hostname || !host) {
		message(messages, "Failed to allocate memory for hostname\n");
		goto finish;
	}

	memcpy(hostname, url + parsed_url.field_data[UF_HOST].off, parsed_url.field_data[UF_HOST].len);
	hostname[parsed_url.field_data[UF_HOST].len] = '\0';

	/* The parser removes the brackets of an IPv6 address, and the Host header needs them */

	sprintf(host, strchr(hostname, ':') ? "[%s]" : "%s", hostname);

	/* Create file */

	if (download->fd < 0) {
		download->fd = open(filepath, O_CREAT | O_WRONLY | O_TRUNC, 0644);
		if (download->fd < 0) {
			message(messages, "Failed to create file '%s'\n", filepath);
			goto finish;
		}
	}

	/* Connection */

	sock = connect_name(hostname, port_str, https, messages);
	if (sock < 0) {
		goto finish;
	}

	/* HTTP Request */

	static const struct http_parser_settings callbacks = {
		.on_header_field = header_field_cb,
		.on_header_value = header_value_cb,
		.on_headers_complete = headers_complete_cb,
	};
	struct http_request req;

	memset(&req, 0, sizeof(req));

	req.method = HTTP_GET;
	req.url = url + parsed_url.field_data[UF_PATH].off;
	req.host = host;

	/* The server needs it in the Host header, to know which of its sites this is for */

	if (strcmp(port_str, https ? "443" : "80")) {
		req.port = port_str;
	}

	req.protocol = "HTTP/1.1";
	req.response = response_cb;
	req.http_cb = &callbacks;
	req.recv_buf = (uint8_t *)response;
	req.recv_buf_len = OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE;
	req.payload_cb = request_sent_cb;

	download->sock = sock;
	download->https = https;
	download->headers_complete = false;
	download->redirected = false;
	download->name_len = 0;
	download->in_value = false;
	download->speed = (struct speed){0};

	int st = http_client_req(sock, &req, SYS_FOREVER_MS, download);
	if (st < 0 && !download->redirected) {
		message(messages, "HTTP Client error %d\n", st);
		goto finish;
	}

	if (download->failed || (!download->complete && !download->redirected)) {
		goto finish;
	}

	rc = 0;

finish:

	if (sock >= 0) {
		/* If the server still has something to send, we do not want it. Otherwise, Zephyr keeps the connection
		 * for some time, and a few redirections are enough to use all the ones that it has. If this is not
		 * possible, only that happens.
		 */

		const struct linger discard = {.l_onoff = 1, .l_linger = 0};

		if (!download->complete) {
			setsockopt(sock, SOL_SOCKET, SO_LINGER, &discard, sizeof(discard));
		}

		close(sock);
	}

	free(host);
	free(hostname);

	free(response);

	return rc;
}

static int download_file(const char *url, const char *filepath, int messages)
{
	int rc;
	struct download download = {.url = url, .fd = -1, .messages = messages};

	/* The URL of the next request */

	char *current = malloc(strlen(url) + 2);
	if (!current) {
		message(messages, "Failed to allocate memory for the URL\n");
		return -1;
	}

	/* What is after this is only for the browser */

	strcpy(current, url);
	current[strcspn(current, "#")] = '\0';
	add_missing_path(current);

	while (!(rc = send_request(&download, current, filepath)) && download.redirected) {
		rc = -1;

		if (download.redirections++ == OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
			message(messages, "Too many redirections. The maximum is %d\n",
				OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
			break;
		}

		if (download.too_long) {
			message(messages, "The URL of the redirection is too long. The maximum is %d characters\n",
				LOCATION_MAX_LEN);
			break;
		}

		if (!download.location_len) {
			message(messages, "The server redirects, but not to where\n");
			break;
		}

		char *next = resolve_location(current, download.location);
		if (!next) {
			message(messages, "Failed to allocate memory for the redirection\n");
			break;
		}

		free(current);
		current = next;

		free(download.location);
		download.location = NULL;
		download.location_len = 0;
	}

	free(current);
	free(download.location);

	/* This writes what is still in the buffers, so it can fail too */

	if (download.fd >= 0 && close(download.fd) && !rc) {
		message(messages, "Failed to write file: errno=%d\n", errno);
		rc = -1;
	}

	if (rc) {
		unlink(filepath);
	}

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	return download_one(url, filepath, messages, download_file);
}
