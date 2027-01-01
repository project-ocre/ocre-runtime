/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>

#include <zephyr/kernel.h>
#include <zephyr/net/http/client.h>
#include <zephyr/net/http/parser_url.h>

#include "fake_http.h"

struct fake_answer fake_answer;
char fake_request[4096];
char fake_host[128];
char fake_header[256];
int fake_timeout;
int fake_requests;
int fake_waits;
int fake_silent_after;
int fake_delay;
int fake_no_place;
bool fake_second_address;
int fake_slept;

int __real_clock_gettime(clockid_t clock, struct timespec *now);

int __wrap_clock_gettime(clockid_t clock, struct timespec *now)
{
	int rc = __real_clock_gettime(clock, now);

	now->tv_sec += (time_t)fake_waits * fake_delay;

	return rc;
}

int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	/* The time that the download gives to the server */

	if (count != 1 || timeout != 60 * MSEC_PER_SEC) {
		abort();
	}

	fake_waits++;

	const bool silent = fake_silent_after && fake_waits >= fake_silent_after;

	fds->revents = silent ? 0 : fds->events;

	return !silent;
}

int32_t k_msleep(int32_t ms)
{
	fake_slept += ms;

	return 0;
}

int __real_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);
int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res);

int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
	struct addrinfo changed = *hints;

	if (fake_second_address) {
		changed.ai_family = AF_INET;
	}

	return __real_getaddrinfo(node, service, &changed, res);
}

int __real_socket(int family, int type, int protocol);
int __wrap_socket(int family, int type, int protocol);

int __wrap_socket(int family, int type, int protocol)
{
	if (fake_no_place) {
		fake_no_place--;
		errno = ENOENT;
		return -1;
	}

	return __real_socket(family, type, protocol);
}

void http_parser_url_init(struct http_parser_url *u)
{
	memset(u, 0, sizeof(*u));
}

static void set(struct http_parser_url *u, enum http_parser_url_fields field, size_t off, size_t len)
{
	if (len) {
		u->field_set |= 1 << field;
		u->field_data[field].off = off;
		u->field_data[field].len = len;
	}
}

int http_parser_parse_url(const char *buf, size_t len, int is_connect, struct http_parser_url *u)
{
	const char *host = strstr(buf, "://");

	(void)len;
	(void)is_connect;

	if (!host) {
		return 1;
	}

	set(u, UF_SCHEMA, 0, host - buf);
	host += strlen("://");

	const bool brackets = *host == '[';

	host += brackets;

	size_t host_len = strcspn(host, brackets ? "]" : ":/?");
	const char *port = host + host_len + brackets;
	size_t port_len = *port == ':' ? strcspn(++port, "/") : 0;

	set(u, UF_HOST, host - buf, host_len);
	set(u, UF_PORT, port - buf, port_len);
	set(u, UF_PATH, port + port_len - buf, strlen(port + port_len));
	u->port = atoi(port);

	/* As in Zephyr, what is before the first invalid character is there. It checks many more. */

	return strpbrk(buf, " \r\n") != NULL;
}

/* Each part is the content of the buffer, so a name or a value can be in several of them. Negative if we do not
 * continue. */
static int send_headers(struct http_request *req, struct http_response *response, void *user_data)
{
	const char *headers = fake_answer.headers ? fake_answer.headers : "";
	const size_t part = fake_answer.headers_part ? fake_answer.headers_part : strlen(headers);
	bool in_value = false;

	for (size_t sent = 0; sent < strlen(headers); sent += part) {
		const char *at = headers + sent;
		const char *end = at + strnlen(at, part);

		while (at < end) {
			const size_t len = strcspn(at, in_value ? "\n" : ":");
			const bool complete = at + len < end;
			const size_t available = complete ? len : (size_t)(end - at);

			if (available) {
				(in_value ? req->http_cb->on_header_value
					  : req->http_cb->on_header_field)(&req->internal.parser, at, available);
			}

			at += available;

			if (complete) {
				at++;
				in_value = !in_value;
			}
		}

		if (sent + part < strlen(headers) && req->response(response, HTTP_DATA_MORE, user_data) < 0) {
			return -ECONNABORTED;
		}
	}

	return req->http_cb->on_headers_complete(&req->internal.parser);
}

/* The parts have chunks, and each part is what the HTTP client receives at once. As in Zephyr, each chunk goes to the
 * callback alone: when the next one is found in the same buffer, and the last one of the buffer at its end.
 */
static int answer_chunks(struct http_request *req, void *user_data)
{
	enum {
		LENGTH,
		EXTENSION,
		DATA,
		DATA_END,
		LAST_LINE
	} state = LENGTH;
	bool complete = false;
	size_t left = 0;
	int total = 0;

	for (const char *const *part = fake_answer.parts; *part; part++) {
		const size_t len = strlen(*part);
		struct http_response response = {
			.recv_buf = req->recv_buf,
			.recv_buf_len = req->recv_buf_len,
			.data_len = len,
			.http_status_code = fake_answer.status,
		};

		if (len > req->recv_buf_len) {
			abort();
		}

		/* What is after it is from another time */

		memset(req->recv_buf, '7', req->recv_buf_len);
		memcpy(req->recv_buf, *part, len);
		total += len;

		for (size_t i = 0; i < len; i++) {
			const char c = (*part)[i];

			if (state == DATA) {
				if (response.body_frag_start &&
				    req->response(&response, HTTP_DATA_MORE, user_data) < 0) {
					return -ECONNABORTED;
				}

				response.body_frag_start = req->recv_buf + i;
				response.body_frag_len = left < len - i ? left : len - i;
				left -= response.body_frag_len;
				i += response.body_frag_len - 1;
				state = left ? DATA : DATA_END;
			} else if (state == LENGTH && isxdigit((unsigned char)c)) {
				left = left * 16 + (isdigit((unsigned char)c) ? c - '0' : tolower(c) - 'a' + 10);
			} else if (state == LENGTH && c == ';') {
				state = EXTENSION;
			} else if (c == '\n') {
				complete = state == LAST_LINE;
				state = state == DATA_END ? LENGTH : left ? DATA : LAST_LINE;
			}
		}

		if (req->response(&response, complete ? HTTP_DATA_FINAL : HTTP_DATA_MORE, user_data) < 0 && !complete) {
			return -ECONNABORTED;
		}
	}

	return complete ? total : -ECONNRESET;
}

/* As in Zephyr: the result of the callback is ignored for the last part, and if there was no answer at all */
static int answer(struct http_request *req, void *user_data)
{
	int total = 0;

	if (fake_answer.parts) {
		struct http_response response = {.recv_buf = req->recv_buf, .recv_buf_len = req->recv_buf_len};

		req->internal.parser.status_code = fake_answer.status;
		req->internal.parser.flags = fake_answer.no_length ? 0
					     : fake_answer.chunked ? F_CHUNKED
								   : F_CONTENTLENGTH;
		response.http_status_code = fake_answer.status;

		int rc = send_headers(req, &response, user_data);
		if (rc < 0) {
			return rc;
		}

		if (fake_answer.chunked) {
			return answer_chunks(req, user_data);
		}
	}

	for (const char *const *part = fake_answer.parts; part && *part; part++) {
		const size_t len = strlen(*part);
		const bool last = !part[1] && !fake_answer.result;
		struct http_response response = {
			.recv_buf = req->recv_buf,
			.recv_buf_len = req->recv_buf_len,
			.http_status_code = fake_answer.status,
		};

		/* There can be something else before and after the data, such as the headers */

		memset(req->recv_buf, '#', req->recv_buf_len);
		memcpy(req->recv_buf + 10, *part, len);
		response.data_len = len + 20;

		if (len) {
			response.body_frag_start = req->recv_buf + 10;
			response.body_frag_len = len;
		}

		int rc = req->response(&response, last ? HTTP_DATA_FINAL : HTTP_DATA_MORE, user_data);
		if (rc < 0 && !last) {
			return -ECONNABORTED;
		}

		total += response.data_len;
	}

	if (!total && !fake_answer.result) {
		struct http_response response = {.recv_buf = req->recv_buf, .recv_buf_len = req->recv_buf_len};

		req->response(&response, HTTP_DATA_FINAL, user_data);
	}

	return fake_answer.result ? fake_answer.result : total;
}

int http_client_req(int sock, struct http_request *req, int32_t timeout, void *user_data)
{
	snprintf(fake_request, sizeof(fake_request), "%s %s", req->host, req->url);
	snprintf(fake_host, sizeof(fake_host), req->port ? "%s:%s" : "%s", req->host, req->port);
	fake_header[0] = '\0';

	for (const char **line = req->header_fields; line && *line; line++) {
		const size_t len = strlen(*line);

		/* As in Zephyr, the caller has to end the lines */

		if (len < 2 || strcmp(*line + len - 2, "\r\n")) {
			abort();
		}

		snprintf(fake_header + strlen(fake_header), sizeof(fake_header) - strlen(fake_header), "%s%.*s",
			 *fake_header ? "\n" : "", (int)len - 2, *line);
	}

	fake_timeout = timeout;
	fake_requests++;
	req->internal.user_data = user_data;

	if (req->payload_cb) {
		int rc = req->payload_cb(sock, req, user_data);
		if (rc < 0) {
			return rc;
		}
	}

	int rc = answer(req, user_data);

	if (fake_answer.next) {
		fake_answer = *fake_answer.next;
	}

	return rc;
}
