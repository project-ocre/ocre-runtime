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
char fake_request[256];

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

	size_t host_len = strcspn(host, ":/");
	const char *port = host + host_len;
	size_t port_len = *port == ':' ? strcspn(++port, "/") : 0;

	set(u, UF_HOST, host - buf, host_len);
	set(u, UF_PORT, port - buf, port_len);
	set(u, UF_PATH, port + port_len - buf, strlen(port + port_len));
	u->port = atoi(port);

	return 0;
}

/* As in Zephyr: the result of the callback is ignored for the last part, and if there was no answer at all */
int http_client_req(int sock, struct http_request *req, int32_t timeout, void *user_data)
{
	int total = 0;

	(void)timeout;

	snprintf(fake_request, sizeof(fake_request), "%s %s", req->host, req->url);

	if (req->payload_cb) {
		int rc = req->payload_cb(sock, req, user_data);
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
