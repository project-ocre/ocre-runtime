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
#include <string.h>

#include <zephyr/net/http/client.h>
#include <zephyr/net/http/parser_url.h>

#include "fake_http.h"

struct fake_answer fake_answer;
char fake_request[4096];
int fake_requests;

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

	size_t host_len = strcspn(host, ":/?");
	const char *port = host + host_len;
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
	(void)timeout;

	snprintf(fake_request, sizeof(fake_request), "%s %s", req->host, req->url);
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
