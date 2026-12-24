/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that uses the memory of the ocre:shared_heap capability. It adds one to a byte, and exits with the value
 * that was there before.
 *
 * Build it with the WASI SDK, and update shared_heap_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -matomics -mbulk-memory \
 *       -Wl,--no-entry -Wl,--export=_start -Wl,--strip-all -o shared_heap.wasm shared_heap.c
 *   xxd -i shared_heap.wasm
 */

#include <stdint.h>

/* The memory is at the end of the address space. Its size is a multiple of this one. */
#define PAGE_SIZE 4096

__attribute__((import_module("wasi_snapshot_preview1"), import_name("proc_exit"))) _Noreturn void
proc_exit(int32_t code);

void _start(void)
{
	volatile uint8_t *byte = (volatile uint8_t *)(uintptr_t)(0u - PAGE_SIZE);

	proc_exit(__atomic_fetch_add(byte, 1, __ATOMIC_SEQ_CST));
}
