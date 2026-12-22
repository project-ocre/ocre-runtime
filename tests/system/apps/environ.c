/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that writes its environment variables to the standard output, with a zero after each one. It calls WASI
 * directly, without the C library, so it stays small enough to be in the tests.
 *
 * Build it with the WASI SDK, and update environ_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -Wl,--no-entry -Wl,--export=_start \
 *       -Wl,--strip-all -o environ.wasm environ.c
 *   xxd -i environ.wasm
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct ciovec {
	const void *buf;
	uint32_t len;
};

IMPORT(environ_sizes_get) int32_t environ_sizes_get(uint32_t *count, uint32_t *size);
IMPORT(environ_get) int32_t environ_get(char **environ, char *buf);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct ciovec *iovs, uint32_t count, uint32_t *written);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

void _start(void)
{
	static char *environ[32];
	static char buf[1024];
	uint32_t count;
	uint32_t size;
	uint32_t written;

	if (environ_sizes_get(&count, &size) || count > 32 || size > sizeof(buf) || environ_get(environ, buf)) {
		proc_exit(1);
	}

	const struct ciovec iov = {.buf = buf, .len = size};

	proc_exit(fd_write(1, &iov, 1, &written) || written != size ? 1 : 0);
}
