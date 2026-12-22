/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used to test if the standard streams are terminals. The exit code has the bit N set if the file descriptor
 * N is one. It calls WASI directly, without the C library, so it stays small enough to be in the tests.
 *
 * Build it with the WASI SDK, and update isatty_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -Wl,--no-entry -Wl,--export=_start \
 *       -Wl,--strip-all -o isatty.wasm isatty.c
 *   xxd -i isatty.wasm
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct fdstat {
	uint8_t filetype;
	uint16_t flags;
	uint64_t rights_base;
	uint64_t rights_inheriting;
};

IMPORT(fd_fdstat_get) int32_t fd_fdstat_get(int32_t fd, struct fdstat *stat);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define FILETYPE_CHARACTER_DEVICE 2

/* fd_seek and fd_tell */
#define SEEK_RIGHTS		  0x24ULL

/* The same as isatty() of the C library, which uses it to decide when to write the output */
static int is_terminal(int32_t fd)
{
	struct fdstat stat;

	return !fd_fdstat_get(fd, &stat) && stat.filetype == FILETYPE_CHARACTER_DEVICE &&
	       !(stat.rights_base & SEEK_RIGHTS);
}

void _start(void)
{
	int32_t result = 0;

	for (int32_t fd = 0; fd < 3; fd++) {
		if (is_terminal(fd)) {
			result |= 1 << fd;
		}
	}

	proc_exit(result);
}
