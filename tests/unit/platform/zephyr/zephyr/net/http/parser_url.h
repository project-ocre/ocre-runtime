/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_PARSER_URL_H
#define FAKE_PARSER_URL_H

#include <stddef.h>
#include <stdint.h>

/* The part of the interface of Zephyr that we use */

enum http_parser_url_fields {
	UF_SCHEMA,
	UF_HOST,
	UF_PORT,
	UF_PATH,
	UF_MAX,
};

struct http_parser_url {
	uint16_t field_set;
	uint16_t port;
	struct {
		uint16_t off;
		uint16_t len;
	} field_data[UF_MAX];
};

void http_parser_url_init(struct http_parser_url *u);
int http_parser_parse_url(const char *buf, size_t len, int is_connect, struct http_parser_url *u);

#endif /* FAKE_PARSER_URL_H */
