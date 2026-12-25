/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that is a web server on port 8080, and always answers "hello". It serves one client after the other, until
 * it is stopped. Needs the networking capability.
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct buffer {
	const void *buf;
	uint32_t len;
};

struct address {
	uint32_t kind;
	uint8_t ip4[4];
	uint16_t port;
	uint8_t only_ip6[12];
};

IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(sock_open) int32_t sock_open(int32_t pool_fd, uint32_t family, uint32_t type, int32_t *fd);
IMPORT(sock_bind) int32_t sock_bind(int32_t fd, const struct address *address);
IMPORT(sock_listen) int32_t sock_listen(int32_t fd, uint32_t backlog);
IMPORT(sock_accept) int32_t sock_accept(int32_t fd, uint32_t flags, int32_t *client);
IMPORT(sock_recv)
int32_t sock_recv(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t flags, uint32_t *n,
		  uint32_t *out_flags);
IMPORT(sock_send)
int32_t sock_send(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t flags, uint32_t *n);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define INET4	      0
#define SOCKET_STREAM 1
#define PORT	      8080

static const char answer[] = "HTTP/1.0 200 OK\r\nContent-Length: 6\r\n\r\nhello\n";

void _start(void)
{
	static char request[4096];
	/* All the addresses */
	const struct address address = {.kind = INET4, .port = PORT};
	const struct buffer in = {.buf = request, .len = sizeof(request)};
	const struct buffer out = {.buf = answer, .len = sizeof(answer) - 1};
	int32_t listener;
	int32_t client;
	uint32_t flags;
	uint32_t n;

	if (sock_open(-1, INET4, SOCKET_STREAM, &listener) || sock_bind(listener, &address) ||
	    sock_listen(listener, 1)) {
		proc_exit(1);
	}

	while (!sock_accept(listener, 0, &client)) {
		if (!sock_recv(client, &in, 1, 0, &n, &flags)) {
			sock_send(client, &out, 1, 0, &n);
		}

		fd_close(client);
	}

	proc_exit(2);
}
