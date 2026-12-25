/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that reads and writes on sockets that are not connected, while it has files open. A descriptor of a socket
 * must never be taken for a file with the same number, and a file never for a socket. Needs the networking and
 * filesystem capabilities.
 *
 * The exit code is 0 on success, or one of the codes below.
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct buffer {
	const void *buf;
	uint32_t len;
};

IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(fd_read) int32_t fd_read(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_seek) int32_t fd_seek(int32_t fd, int64_t offset, uint32_t whence, uint64_t *position);
IMPORT(sock_open) int32_t sock_open(int32_t pool_fd, uint32_t family, uint32_t type, int32_t *fd);
IMPORT(sock_send)
int32_t sock_send(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t flags, uint32_t *n);
IMPORT(sock_recv)
int32_t sock_recv(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t flags, uint32_t *n,
		  uint32_t *out_flags);
IMPORT(sock_shutdown) int32_t sock_shutdown(int32_t fd, uint32_t how);
IMPORT(sock_get_reuse_addr) int32_t sock_get_reuse_addr(int32_t fd, uint8_t *reuse);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define STDOUT	      1
#define ROOT	      3
#define O_CREAT	      1
#define FOLLOW	      1
#define RIGHTS_FILE   0x66ULL /* fd_read, fd_seek, fd_tell and fd_write */
#define INET4	      0
#define SOCKET_STREAM 1
#define SHUTDOWN_BOTH 3
#define ENOTSOCK      57

#define FILES	      3
#define SOCKETS	      3

#define EXIT_SETUP    1
#define EXIT_READ     2 /* Reading a socket that is not connected works */
#define EXIT_WRITE    3 /* Writing to it works */
#define EXIT_FILE     4 /* The content or the position of a file has changed */
#define EXIT_SOCKET   5 /* It cannot create a socket */
#define EXIT_NOT_SOCK 6 /* A function for sockets does not refuse a file */

/* These do not need any right */
static void check_not_a_socket(int32_t fd)
{
	uint8_t reuse;

	if (sock_shutdown(fd, SHUTDOWN_BOTH) != ENOTSOCK || sock_get_reuse_addr(fd, &reuse) != ENOTSOCK) {
		proc_exit(EXIT_NOT_SOCK);
	}
}

void _start(void)
{
	static char data[8];
	int32_t files[FILES];
	int32_t sockets[SOCKETS];
	uint64_t position;
	uint32_t n;

	const struct buffer secret = {.buf = "secret", .len = 6};
	const struct buffer other = {.buf = "socket", .len = 6};
	const struct buffer in = {.buf = data, .len = sizeof(data)};

	for (int i = 0; i < FILES; i++) {
		const char name = 'a' + i;

		if (path_open(ROOT, FOLLOW, &name, 1, O_CREAT, RIGHTS_FILE, 0, 0, &files[i]) ||
		    fd_write(files[i], &secret, 1, &n) || n != 6 || fd_seek(files[i], 0, 0, &position)) {
			proc_exit(EXIT_SETUP);
		}
	}

	for (int i = 0; i < SOCKETS; i++) {
		if (sock_open(-1, INET4, SOCKET_STREAM, &sockets[i])) {
			proc_exit(EXIT_SOCKET);
		}
	}

	for (int i = 0; i < SOCKETS; i++) {
		if (!fd_read(sockets[i], &in, 1, &n)) {
			proc_exit(EXIT_READ);
		}

		if (!fd_write(sockets[i], &other, 1, &n)) {
			proc_exit(EXIT_WRITE);
		}
	}

	check_not_a_socket(STDOUT);
	check_not_a_socket(ROOT);

	for (int i = 0; i < FILES; i++) {
		uint32_t flags;

		check_not_a_socket(files[i]);

		if (sock_send(files[i], &other, 1, 0, &n) != ENOTSOCK ||
		    sock_recv(files[i], &in, 1, 0, &n, &flags) != ENOTSOCK) {
			proc_exit(EXIT_NOT_SOCK);
		}

		if (fd_read(files[i], &in, 1, &n) || n != 6 || data[0] != 's' || data[1] != 'e' || data[5] != 't') {
			proc_exit(EXIT_FILE);
		}
	}

	proc_exit(0);
}
