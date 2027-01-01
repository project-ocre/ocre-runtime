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

#include <zephyr/kernel.h>
#include <zephyr/net/http/parser_url.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/http/status.h>
#include <zephyr/sys/util.h>

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <zephyr/net/socket.h>
#include <zephyr/sys/fdtable.h>
#include <zephyr/net/tls_credentials.h>
#endif

#ifdef CONFIG_OCRE_TLS_EXTERNAL_RAM
#include <mbedtls/platform.h>
#include <zephyr/init.h>
#include <zephyr/multi_heap/shared_multi_heap.h>
#include <zephyr/sys/math_extras.h>
#endif

#include <ocre/platform/download.h>

#include "../common/download.h"
#include "../common/proxy.h"

/* Zephyr also counts the generator of native_sim as a source for keys, but its numbers are always the same ones */

#if defined(CONFIG_OCRE_DOWNLOAD_HTTPS) && !defined(CONFIG_OCRE_TLS_TEST_RANDOM) &&                                    \
	(!defined(CONFIG_CSPRNG_ENABLED) || defined(CONFIG_TEST_CSPRNG_GENERATOR) ||                                   \
	 defined(CONFIG_FAKE_ENTROPY_NATIVE_SIM))
#error "CONFIG_OCRE_DOWNLOAD_HTTPS needs a source of random numbers in the hardware (zephyr,entropy in the devicetree)"
#endif

#define OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE (256)

#define TIMEOUT_MS			   (OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS * MSEC_PER_SEC)

/* The ones of GitHub releases have about 950 characters. Other storage services also have a signature there. */
#define LOCATION_MAX_LEN		   2048

/* A connection that has ended keeps its place for CONFIG_NET_TCP_TIME_WAIT_DELAY, or longer if the server is slow */
#define PLACE_TIMEOUT_MS		   5000
#define PLACE_RETRY_MS			   50

/* No header that is important for us has a longer name */
#define HEADER_NAME_MAX_LEN		   31

struct download {
	int redirections;

	/* The last request */
	int sock;
	bool https;
	bool from_proxy; /* The answer comes from a proxy, which can also have its own ones */
	bool headers_complete;
	bool has_length;
	bool redirected;
	bool answered; /* There is no file, but the status is enough */
	bool complete; /* We got everything */
	struct speed speed;

	/* The current header. A name or a value can arrive in several parts. */
	size_t name_len;
	char name[HEADER_NAME_MAX_LEN + 1];
	bool in_value;
	char *value; /* NULL if nobody needs it */
	size_t value_len;

	/* The Location header, only for the redirections */
	bool too_long;
	char *location;
};

/* The HTTP client waits with poll(), and its only time limit is for the complete request. A large image on a slow
 * connection needs more than any limit. So this waits before the HTTP client does, with a limit for the next data only.
 * Then the HTTP client finds the data, or the end of the connection, and does not wait, also if its own limit is over.
 * That one is only for sending the request. received is what arrived since the last call.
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
		fail(ERROR_TOO_SLOW);
		return -1;
	}

	if (!download->https) {
		if (!poll(&pfd, 1, TIMEOUT_MS)) {
			fail(ERROR_TOO_SLOW);
			return -1;
		}

		return 0;
	}

	/* It has this limit as SO_RCVTIMEO */

	if (recv(download->sock, &nothing, 0, 0) < 0) {
		fail(errno == EAGAIN ? ERROR_TOO_SLOW : ERROR_ANSWER);
		return -1;
	}

	/* Without anything to read, the server has closed the connection */

	return poll(&pfd, 1, 0) > 0 ? 0 : -1;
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

/* The value is complete */
static void finish_header(struct download *download, int status)
{
	if (!download->in_value) {
		return;
	}

	if (download->value && !strcasecmp(download->name, "Location") && is_redirection(status)) {
		/* If there are more than one, use the first, as on Linux */

		if (!download->location) {
			download->location = download->value;
			download->value = NULL;
		}
	} else if (download->value && wanted->header) {
		wanted->header(wanted->arg, download->name, download->value);
	}

	free(download->value);
	download->value = NULL;
	download->value_len = 0;
	download->in_value = false;
	download->name_len = 0;
	download->name[0] = '\0';
}

static int header_field_cb(struct http_parser *parser, const char *at, size_t len)
{
	struct download *download = get_download(parser);

	finish_header(download, parser->status_code);

	/* One that is too long stays empty */

	if (download->name_len + len <= HEADER_NAME_MAX_LEN) {
		memcpy(download->name + download->name_len, at, len);
		download->name[download->name_len + len] = '\0';
	} else {
		download->name[0] = '\0';
		len = HEADER_NAME_MAX_LEN + 1;
	}

	download->name_len += len;

	return 0;
}

static int header_value_cb(struct http_parser *parser, const char *at, size_t len)
{
	struct download *download = get_download(parser);
	const bool is_location = !strcasecmp(download->name, "Location") && is_redirection(parser->status_code);

	download->in_value = true;

	if (reason[0] || !download->name[0] || (is_location ? download->location != NULL : !wanted->header)) {
		return 0;
	}

	if (download->value_len + len > LOCATION_MAX_LEN) {
		/* The next parts of it do not fit either */

		download->too_long = download->too_long || is_location;
		download->value_len = LOCATION_MAX_LEN;
		free(download->value);
		download->value = NULL;
		return 0;
	}

	char *value = realloc(download->value, download->value_len + len + 1);
	if (!value) {
		fail(ERROR_NO_MEMORY);
		return 0;
	}

	memcpy(value + download->value_len, at, len);
	download->value = value;
	download->value_len += len;
	value[download->value_len] = '\0';

	return 0;
}

static int headers_complete_cb(struct http_parser *parser)
{
	struct download *download = get_download(parser);

	finish_header(download, parser->status_code);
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

	if (reason[0]) {
		return -1;
	}

	/* Everything before the body can also arrive in several parts */

	if (!download->headers_complete && final_data == HTTP_DATA_MORE) {
		return wait_for_data(download, rsp->data_len);
	}

	const bool from_proxy = download->from_proxy && rsp->http_status_code == PROXY_STATUS_LOGIN;

	if (wanted->status && !from_proxy) {
		*wanted->status = rsp->http_status_code;
	}

	/* It can have a body with an explanation, which must not be in the file. So end here. If it does not say to
	 * where, it is an error like the others.
	 */

	if ((download->location && *download->location) || download->too_long) {
		download->redirected = true;
		return -1;
	}

	if (wanted->status && !from_proxy) {
		download->answered = rsp->http_status_code && !has_file(rsp->http_status_code);

		if (download->answered) {
			return -1;
		}
	}

	if (!has_file(rsp->http_status_code)) {
		/* There is none if the server has closed the connection before */

		if (download->from_proxy && rsp->http_status_code == HTTP_407_PROXY_AUTHENTICATION_REQUIRED) {
			fail(ERROR_PROXY_LOGIN);
		} else if (rsp->http_status_code) {
			fail(ERROR_STATUS, rsp->http_status_code);
		}

		return -1;
	}

	/* Then only the end of the connection tells that the file is complete. But anybody in the network can close it,
	 * and the socket does not tell if it was the server.
	 */

	if (download->https && !download->has_length) {
		fail(ERROR_UNKNOWN_LENGTH);
		return -1;
	}

	if (rsp->body_frag_start && write_output(rsp->body_frag_start, rsp->body_frag_len)) {
		return -1;
	}

	download->complete = final_data == HTTP_DATA_FINAL;

	return download->complete || has_next_chunk(rsp) ? 0 : wait_for_data(download, rsp->data_len);
}

#ifdef CONFIG_OCRE_TLS_EXTERNAL_RAM
/* The heap of the C library is in the internal RAM. If something else needs a part of it, such as the SSH server, there
 * is not enough for a large certificate, and Mbed TLS only tells that the certificate is not trusted. Zephyr has the
 * option CONFIG_MBEDTLS_ENABLE_HEAP to put it somewhere else, but this heap is always reserved, and its size is fixed.
 */
static void *allocate_external(size_t count, size_t size)
{
	size_t len;

	if (size_mul_overflow(count, size, &len)) {
		return NULL;
	}

	void *ptr = shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, sizeof(uint64_t), len);
	if (ptr) {
		memset(ptr, 0, len);
	}

	return ptr;
}

static int use_external_ram(void)
{
	return mbedtls_platform_set_calloc_free(allocate_external, shared_multi_heap_free);
}

/* Before the first allocation, which is in the initialization of Mbed TLS */
#define USE_EXTERNAL_RAM_PRIORITY 0
BUILD_ASSERT(USE_EXTERNAL_RAM_PRIORITY < CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);

SYS_INIT(use_external_ram, POST_KERNEL, USE_EXTERNAL_RAM_PRIORITY);
#endif

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
/* A string in the PEM format. It is empty if the build has no certificates. */
static const unsigned char ca_certificates[] = {
#include "ca_certificates.inc"
};

/* For the certificates that are only for one download */
#define SPECIAL_SEC_TAG (CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG + 1)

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
static int configure_tls(int sock, const char *hostname, uint32_t *problems)
{
	/* The special ones of this download are the first, because the others do not have to exist then */

	const sec_tag_t tags[] = {SPECIAL_SEC_TAG, CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG};
	const sec_tag_t *const usual = &tags[1];
	const char *special = wanted->certificates;
	const int verify = TLS_PEER_VERIFY_REQUIRED;
	const struct zsock_tls_cert_verify_cb callback = {.cb = verify_cb, .ctx = problems};
	const struct timeval timeout = {.tv_sec = TIMEOUT_MS / MSEC_PER_SEC};

	/* If the application or the last download has already added them, this fails, and it is fine */

	if (sizeof(ca_certificates) > 1) {
		tls_credential_add(*usual, TLS_CREDENTIAL_CA_CERTIFICATE, ca_certificates, sizeof(ca_certificates));
	}

	if (special) {
		tls_credential_add(tags[0], TLS_CREDENTIAL_CA_CERTIFICATE, special, strlen(special) + 1);
	}

	int rc = setsockopt(sock, SOL_TLS, TLS_SEC_TAG_LIST, special ? tags : usual,
			    special ? sizeof(tags) : sizeof(*usual));

	if (rc && special) {
		rc = setsockopt(sock, SOL_TLS, TLS_SEC_TAG_LIST, tags, sizeof(tags[0]));
	}

	if (rc) {
		if (errno == ENOENT) {
			fail("This firmware has no trusted certificates for https");
		} else {
			fail("Failed to use the trusted certificates: %s", strerror(errno));
		}

		return -1;
	}

	if (setsockopt(sock, SOL_TLS, TLS_PEER_VERIFY, &verify, sizeof(verify)) ||
	    setsockopt(sock, SOL_TLS, TLS_HOSTNAME, hostname, strlen(hostname) + 1) ||
	    setsockopt(sock, SOL_TLS, TLS_CERT_VERIFY_CALLBACK, &callback, sizeof(callback)) ||
	    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
	    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout))) {
		fail("Failed to configure TLS: %s", strerror(errno));
		return -1;
	}

	return 0;
}
#endif

/* What Zephyr returns if CONFIG_NET_MAX_CONTEXTS or CONFIG_NET_MAX_CONN is too small for one more connection */
#define NO_PLACE ENOENT

/* Returns the socket, or -1 on error. If errno is NO_PLACE then, there is no reason yet. */
static int try_to_connect(const struct addrinfo *address, const char *hostname, bool https)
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
		const int error = errno;

		if (error != NO_PLACE) {
			fail("Failed to create a socket: %s", strerror(error));
		}

		errno = error;
		return -1;
	}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	if (https && configure_tls(sock, hostname, &problems)) {
		close(sock);
		errno = EINVAL;
		return -1;
	}
#endif

	/* With TLS, this is also the handshake */

	if (connect(sock, address->ai_addr, address->ai_addrlen)) {
		const int error = errno;

		close(sock);

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
		if (explain_certificate(problems, hostname)) {
			errno = ECONNABORTED;
			return -1;
		}

		if (https && error == ECONNABORTED) {
			fail(ERROR_TLS, hostname);
			errno = error;
			return -1;
		}
#endif

		if (error == ETIMEDOUT) {
			fail(ERROR_TOO_SLOW);
		} else if (error != NO_PLACE) {
			fail(ERROR_CONNECT, hostname, strerror(error));
		}

		errno = error;
		return -1;
	}

	/* It does not matter if another address of the server has failed before */

	reason[0] = '\0';

	return sock;
}

/* Returns the socket, or -1 on error. Each request of a registry has its own connection, so several images one after
 * the other can need all the places. They are free again after a moment. remaining_ms is how long this can wait, and is
 * less afterwards.
 */
static int connect_server(const struct addrinfo *address, const char *hostname, bool https, int *remaining_ms)
{
	int sock;

	while ((sock = try_to_connect(address, hostname, https)) < 0 && errno == NO_PLACE) {
		if (*remaining_ms <= 0) {
			fail("All the connections of this firmware are in use. Try again later, or increase "
			     "CONFIG_NET_MAX_CONTEXTS and CONFIG_NET_MAX_CONN");
			break;
		}

		k_msleep(PLACE_RETRY_MS);
		*remaining_ms -= PLACE_RETRY_MS;
	}

	return sock;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
/* With a proxy, TLS has to use a connection that already exists. But a TLS socket of Zephyr always opens its own one,
 * as a normal socket for TCP. So this is another kind of socket, which only exists for this moment, and gives it the
 * connection to the proxy.
 */
static struct {
	int sock;
	k_tid_t thread;
	struct socket_op_vtable functions;
} tunnel = {.sock = -1};

static bool wants_tunnel(int family, int type, int protocol)
{
	ARG_UNUSED(family);

	return tunnel.sock >= 0 && tunnel.thread == k_current_get() && type == SOCK_STREAM && protocol == IPPROTO_TCP;
}

static int connect_tunnel(void *obj, const struct net_sockaddr *address, net_socklen_t len)
{
	/* It is already connected */

	ARG_UNUSED(obj);
	ARG_UNUSED(address);
	ARG_UNUSED(len);

	return 0;
}

static int take_tunnel(int family, int type, int protocol)
{
	const struct fd_op_vtable *functions;
	const int sock = tunnel.sock;

	ARG_UNUSED(family);
	ARG_UNUSED(type);
	ARG_UNUSED(protocol);

	void *obj = zvfs_get_fd_obj_and_vtable(sock, &functions, NULL);
	if (!obj) {
		return -1;
	}

	/* Everything else is the same as before. There is only one download at a time. */

	tunnel.functions = *CONTAINER_OF(functions, struct socket_op_vtable, fd_vtable);
	tunnel.functions.connect = connect_tunnel;
	tunnel.sock = -1;
	zvfs_finalize_typed_fd(sock, obj, &tunnel.functions.fd_vtable, ZVFS_MODE_IFSOCK);

	return sock;
}

/* Before all the others */
NET_SOCKET_REGISTER(ocre_tunnel, 10, NET_AF_UNSPEC, wants_tunnel, take_tunnel);

/* Returns the TLS socket, or -1 on error. The connection to the proxy belongs to it, or is closed. */
static int start_tls(int sock, const char *hostname)
{
	/* Nobody uses the address, but TLS needs one */

	struct sockaddr_storage peer = {0};
	socklen_t len = sizeof(peer);

	if (getpeername(sock, (struct sockaddr *)&peer, &len)) {
		fail(ERROR_ANSWER);
		close(sock);
		return -1;
	}

	const struct addrinfo address = {
		.ai_family = peer.ss_family,
		.ai_socktype = SOCK_STREAM,
		.ai_addr = (struct sockaddr *)&peer,
		.ai_addrlen = len,
	};

	tunnel.thread = k_current_get();
	tunnel.sock = sock;

	/* The connection to the proxy has a place already, and is gone after the first attempt */

	int remaining_ms = 0;
	const int ret = connect_server(&address, hostname, true, &remaining_ms);

	if (tunnel.sock >= 0) {
		/* There was a problem before it was used */

		close(tunnel.sock);
		tunnel.sock = -1;
	}

	return ret;
}
#endif

/* Connect to the first address that works. Returns the socket, or -1 on error.
 *
 * Do not ask for both families at once: if the DNS server does not answer for IPv6, getaddrinfo() of Zephyr 4.5.1
 * fails, also if it has found an IPv4 address.
 */
static int connect_name(const char *hostname, const char *port, bool https)
{
	static const int families[] = {AF_INET, AF_INET6};
	int remaining_ms = PLACE_TIMEOUT_MS;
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
			sock = connect_server(address, hostname, https, &remaining_ms);
		}

		freeaddrinfo(res);
	}

	if (!found) {
		fail(ERROR_ADDRESS, hostname);
	}

	return sock;
}

/* Connect to the server, or to the proxy. host is the name for the Host header. Returns the socket, or -1 on error. */
static int connect_for_url(const struct proxy *proxy, const char *hostname, const char *host, const char *port,
			   bool https)
{
	if (!proxy->url) {
		return connect_name(hostname, port, https);
	}

	const int sock = connect_name(proxy->host, proxy->port, false);

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	if (https && sock >= 0) {
		if (ask_proxy(sock, proxy, host, port)) {
			close(sock);
			return -1;
		}

		return start_tls(sock, hostname);
	}
#else
	(void)host;
#endif

	return sock;
}

static bool has_schema(const char *url, const struct http_parser_url *parsed, const char *schema)
{
	return parsed->field_data[UF_SCHEMA].len == strlen(schema) &&
	       !strncasecmp(url + parsed->field_data[UF_SCHEMA].off, schema, strlen(schema));
}

/* The ones of the caller, and the one for the proxy, which has the end of its line already. They are all in one block,
 * after the pointers. Returns NULL if there is not enough memory.
 */
static const char **make_headers(const char *for_proxy)
{
	size_t count = 0;
	size_t size = strlen(for_proxy) + 1;

	for (; wanted->headers && wanted->headers[count]; count++) {
		size += strlen(wanted->headers[count]) + sizeof("\r\n");
	}

	const char **headers = malloc((count + 2) * sizeof(*headers) + size);
	if (!headers) {
		return NULL;
	}

	char *text = (char *)&headers[count + 2];

	for (size_t i = 0; i < count; i++) {
		headers[i] = text;
		text += sprintf(text, "%s\r\n", wanted->headers[i]) + 1;
	}

	strcpy(text, for_proxy);
	headers[count] = *text ? text : NULL;
	headers[count + 1] = NULL;

	return headers;
}

/* Send one request. If this succeeds, the file is complete, or the server has redirected us. */
static int send_request(struct download *download, const char *url)
{
	int rc = -1;
	int sock = -1;
	char *hostname = NULL;
	char *host = NULL;
	char *response = NULL;
	const char **headers = NULL;
	struct proxy proxy = {0};

	/* Parse URL */

	struct http_parser_url parsed_url;
	http_parser_url_init(&parsed_url);
	const bool invalid = http_parser_parse_url(url, strlen(url), 0, &parsed_url);

	/* The parser takes the first letters, even if nothing after them says that they are the schema */

	if (!(parsed_url.field_set & (1 << UF_SCHEMA)) ||
	    url[parsed_url.field_data[UF_SCHEMA].off + parsed_url.field_data[UF_SCHEMA].len] != ':') {
		fail(ERROR_INVALID_URL);
		goto finish;
	}

	char port_str[6];

	const bool https = has_schema(url, &parsed_url, "https");

	if (https && IS_ENABLED(CONFIG_OCRE_DOWNLOAD_HTTPS)) {
		strcpy(port_str, "443");
	} else if (has_schema(url, &parsed_url, "http")) {
		strcpy(port_str, "80");
	} else {
		fail(ERROR_SCHEMA);
		goto finish;
	}

	/* Without encryption, anybody in the network could change the image */

	if (download->https && !https) {
		fail(ERROR_NOT_ENCRYPTED);
		goto finish;
	}

	if (invalid || !(parsed_url.field_set & (1 << UF_HOST)) || !(parsed_url.field_set & (1 << UF_PATH)) ||
	    parsed_url.field_data[UF_PORT].len >= sizeof(port_str)) {
		fail(ERROR_INVALID_URL);
		goto finish;
	}

	if (parsed_url.field_set & (1 << UF_PORT)) {
		memcpy(port_str, url + parsed_url.field_data[UF_PORT].off, parsed_url.field_data[UF_PORT].len);
		port_str[parsed_url.field_data[UF_PORT].len] = '\0';
	}

	response = malloc(OCRE_DOWNLOAD_RESPONSE_BUFFER_SIZE);
	if (!response) {
		fail(ERROR_NO_MEMORY);
		goto finish;
	}

	hostname = malloc(parsed_url.field_data[UF_HOST].len + 1);
	host = malloc(parsed_url.field_data[UF_HOST].len + strlen("[]") + 1);
	if (!hostname || !host) {
		fail(ERROR_NO_MEMORY);
		goto finish;
	}

	memcpy(hostname, url + parsed_url.field_data[UF_HOST].off, parsed_url.field_data[UF_HOST].len);
	hostname[parsed_url.field_data[UF_HOST].len] = '\0';

	/* The parser removes the brackets of an IPv6 address, and the Host header needs them */

	sprintf(host, strchr(hostname, ':') ? "[%s]" : "%s", hostname);

	/* Connection */

	if (find_proxy(&proxy, url)) {
		goto finish;
	}

	sock = connect_for_url(&proxy, hostname, host, port_str, https);
	if (sock < 0) {
		goto finish;
	}

	/* HTTP Request */

	static const struct http_parser_settings callbacks = {
		.on_header_field = header_field_cb,
		.on_header_value = header_value_cb,
		.on_headers_complete = headers_complete_cb,
	};
	const bool for_proxy = proxy.url && !https;

	headers = make_headers(for_proxy ? proxy.headers : "");
	if (!headers) {
		fail(ERROR_NO_MEMORY);
		goto finish;
	}

	struct http_request req;

	memset(&req, 0, sizeof(req));

	req.method = HTTP_GET;

	/* A proxy has to know the server too. With https, it does not see the request. */

	req.url = for_proxy ? url : url + parsed_url.field_data[UF_PATH].off;
	req.header_fields = headers;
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
	download->from_proxy = for_proxy;
	download->headers_complete = false;
	download->redirected = false;
	download->answered = false;
	download->name_len = 0;
	download->name[0] = '\0';
	download->value_len = 0;
	download->in_value = false;
	download->speed = (struct speed){0};

	const int st = http_client_req(sock, &req, TIMEOUT_MS, download);

	if (st == -ETIMEDOUT) {
		fail(ERROR_TOO_SLOW);
	}

	if (!download->redirected && !download->answered && (st < 0 || !download->complete)) {
		fail(ERROR_ANSWER);
	}

	rc = reason[0] ? -1 : 0;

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

	free_proxy(&proxy);
	free(headers);
	free(host);
	free(hostname);

	free(response);

	return rc;
}

static int download_file(const char *url)
{
	int rc;
	struct download download = {0};

	/* The URL of the next request */

	char *current = malloc(strlen(url) + 2);
	if (!current) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	/* What is after this is only for the browser */

	strcpy(current, url);
	current[strcspn(current, "#")] = '\0';
	add_missing_path(current);

	while (!(rc = send_request(&download, current)) && download.redirected) {
		rc = -1;

		if (wanted->keep_redirection && !download.too_long) {
			rc = tell_location(current, download.location);
			break;
		}

		if (download.redirections++ == OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
			fail(ERROR_REDIRECTIONS, OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
			break;
		}

		if (download.too_long) {
			fail("The URL of the redirection is too long. The maximum is %d characters", LOCATION_MAX_LEN);
			break;
		}

		char *next = resolve_location(current, download.location);
		if (!next) {
			fail(ERROR_NO_MEMORY);
			break;
		}

		free(current);
		current = next;

		free(download.location);
		download.location = NULL;
	}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	/* The memory belongs to the caller. If there are none, this does nothing. */

	(void)tls_credential_delete(SPECIAL_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE);
#endif

	free(current);
	free(download.value);
	free(download.location);

	return rc;
}

int ocre_platform_download(struct ocre_platform_downloads *downloads, const struct ocre_platform_request *request,
			   struct ocre_error *error)
{
	(void)downloads;

	return download_one(request, error, download_file);
}
