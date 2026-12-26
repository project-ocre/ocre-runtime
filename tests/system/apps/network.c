/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Program that sends and receives data with TCP. Needs the networking capability. The first argument is what it does:
 *
 * connect ADDRESS PORT TEXT  Send a line to a server, and write everything that it answers. The address is IPv4.
 * listen PORT CLIENTS        Write "ready", and send back everything that the clients send, one after the other. End
 *                            after this number of clients.
 *
 * If a function fails, the exit code is the error of WASI. For example, 2 is EACCES.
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

IMPORT(args_sizes_get) int32_t args_sizes_get(uint32_t *count, uint32_t *size);
IMPORT(args_get) int32_t args_get(char **args, char *data);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(sock_open) int32_t sock_open(int32_t pool_fd, uint32_t family, uint32_t type, int32_t *fd);
IMPORT(sock_connect) int32_t sock_connect(int32_t fd, const struct address *address);
IMPORT(sock_bind) int32_t sock_bind(int32_t fd, const struct address *address);
IMPORT(sock_set_reuse_addr) int32_t sock_set_reuse_addr(int32_t fd, int32_t reuse);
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
#define EXIT_USAGE    200

static void check(int32_t error)
{
	if (error) {
		proc_exit(error);
	}
}

static uint32_t length(const char *text)
{
	uint32_t len = 0;

	while (text[len]) {
		len++;
	}

	return len;
}

/* Returns the number, and leaves the text after it */
static uint32_t number(const char **text)
{
	uint32_t n = 0;

	for (; **text >= '0' && **text <= '9'; (*text)++) {
		n = n * 10 + (uint32_t)(**text - '0');
	}

	return n;
}

static void send_all(int32_t fd, const char *data, uint32_t len)
{
	while (len) {
		uint32_t n = 0;
		const struct buffer out = {data, len};

		check(sock_send(fd, &out, 1, 0, &n));
		data += n;
		len -= n;
	}
}

/* Returns 0 if the other side has closed the connection */
static uint32_t receive(int32_t fd, char *data, uint32_t size)
{
	uint32_t n = 0;
	uint32_t flags;
	const struct buffer in = {data, size};

	check(sock_recv(fd, &in, 1, 0, &n, &flags));

	return n;
}

void _start(void)
{
	static char *args[8];
	static char strings[512];
	static char data[512];
	struct address address = {.kind = INET4};
	uint32_t count, size, n;
	int32_t fd;

	if (args_sizes_get(&count, &size) || count > 8 || size > sizeof(strings) || args_get(args, strings) ||
	    (count != 4 && count != 5)) {
		proc_exit(EXIT_USAGE);
	}

	const char *text = args[count == 5 ? 3 : 2];

	address.port = (uint16_t)number(&text);
	check(sock_open(-1, INET4, SOCKET_STREAM, &fd));

	if (count == 5) {
		text = args[2];
		for (int i = 0; i < 4; i++) {
			address.ip4[i] = (uint8_t)number(&text);
			text += *text == '.';
		}

		check(sock_connect(fd, &address));
		send_all(fd, args[4], length(args[4]));
		send_all(fd, "\n", 1);

		while ((n = receive(fd, data, sizeof(data)))) {
			const struct buffer out = {data, n};

			check(fd_write(1, &out, 1, &n));
		}

		return;
	}

	/* The system can still know the connections of another server with this port, which has already ended */

	check(sock_set_reuse_addr(fd, 1));

	/* All the addresses */

	check(sock_bind(fd, &address));
	check(sock_listen(fd, 1));

	const struct buffer ready = {"ready\n", 6};

	check(fd_write(1, &ready, 1, &n));

	text = args[3];
	for (uint32_t clients = number(&text); clients; clients--) {
		int32_t client;

		check(sock_accept(fd, 0, &client));

		while ((n = receive(client, data, sizeof(data)))) {
			send_all(client, data, n);
		}

		fd_close(client);
	}
}
