/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that reads and writes on sockets that are not connected, while it has files open. A descriptor of a socket
 * must never be taken for a file with the same number. Needs the networking and filesystem capabilities.
 *
 * The exit code is 0 on success, or one of the codes below.
 *
 * Build it with the WASI SDK, and update sockets_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -Wl,--no-entry -Wl,--export=_start \
 *       -Wl,--strip-all -o sockets.wasm sockets.c
 *   xxd -i sockets.wasm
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
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define ROOT	      3
#define O_CREAT	      1
#define FOLLOW	      1
#define RIGHTS_FILE   0x66ULL /* fd_read, fd_seek, fd_tell and fd_write */
#define INET4	      0
#define SOCKET_STREAM 1

#define FILES	      3
#define SOCKETS	      3

#define EXIT_SETUP    1
#define EXIT_READ     2 /* Reading a socket that is not connected works */
#define EXIT_WRITE    3 /* Writing to it works */
#define EXIT_FILE     4 /* The content or the position of a file has changed */
#define EXIT_SOCKET   5 /* It cannot create a socket */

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

	for (int i = 0; i < FILES; i++) {
		if (fd_read(files[i], &in, 1, &n) || n != 6 || data[0] != 's' || data[1] != 'e' || data[5] != 't') {
			proc_exit(EXIT_FILE);
		}
	}

	proc_exit(0);
}
