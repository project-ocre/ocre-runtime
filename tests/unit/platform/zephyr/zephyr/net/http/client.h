/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_CLIENT_H
#define FAKE_CLIENT_H

#include <stddef.h>
#include <stdint.h>

/* The part of the interface of Zephyr that we use */

#define MSEC_PER_SEC   1000
#define SYS_FOREVER_MS (-1)

enum http_method {
	HTTP_GET = 1,
};

enum http_final_call {
	HTTP_DATA_MORE = 0,
	HTTP_DATA_FINAL = 1,
};

enum flags {
	F_CHUNKED = 1 << 0,
	F_CONTENTLENGTH = 1 << 7,
};

struct http_parser {
	unsigned int flags;
	unsigned int status_code;
};

typedef int (*http_data_cb)(struct http_parser *parser, const char *at, size_t length);
typedef int (*http_cb)(struct http_parser *parser);

struct http_parser_settings {
	http_data_cb on_header_field;
	http_data_cb on_header_value;
	http_cb on_headers_complete;
};

struct http_response {
	uint8_t *body_frag_start;
	size_t body_frag_len;
	uint8_t *recv_buf;
	size_t recv_buf_len;
	size_t data_len;
	uint16_t http_status_code;
};

typedef int (*http_response_cb_t)(struct http_response *rsp, enum http_final_call final_data, void *user_data);

struct http_request;

typedef int (*http_payload_cb_t)(int sock, struct http_request *req, void *user_data);

struct http_request {
	struct {
		struct http_parser parser;
		void *user_data;
	} internal;
	enum http_method method;
	http_response_cb_t response;
	http_payload_cb_t payload_cb;
	const struct http_parser_settings *http_cb;
	uint8_t *recv_buf;
	size_t recv_buf_len;
	const char *url;
	const char *protocol;
	const char *host;
	const char *port;
	const char **header_fields;
};

int http_client_req(int sock, struct http_request *req, int32_t timeout, void *user_data);

#endif /* FAKE_CLIENT_H */
