<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr Platform

This page describes how Ocre does [what it needs from the system](Platform.md) on Zephyr. It is for who changes Ocre. The code is in `src/platform/zephyr`. For the options of an application, check [Configuration for Zephyr](ZephyrConfiguration.md).

In Zephyr, the POSIX API is selected by the `CONFIG_POSIX_API` configuration option. `CONFIG_OCRE` enables it.

## runtime engine

WAMR, the runtime engine, supports Zephyr. Its code for it is not a part of Ocre.

Check the [WAMR porting guide](https://github.com/bytecodealliance/wasm-micro-runtime/blob/main/doc/port_wamr.md) for what it needs from a system.

## container loading

For loading the container into the memory, we use `open(2)`, `malloc(3)` and `read(2)`. Zephyr does not support `mmap(2)`, and file streams were broken in Zephyr 4.3.0. This was not checked again in newer versions.

Check `src/platform/posix/file_alloc_read.c` for the implementation.

## user memory

If `CONFIG_SHARED_MULTI_HEAP` is disabled, there is no tiered memory API, and these are implemented as `aligned_alloc(3)`, `realloc(3)` and `free(3)`.

If `CONFIG_SHARED_MULTI_HEAP` is enabled, then these are implemented as `shared_multi_heap_aligned_alloc()` with `SMH_REG_ATTR_EXTERNAL` and `shared_multi_heap_free()`. In this case, `ocre_platform_realloc()` is not implemented: it always returns `NULL`.

Check Zephyr's [Shared Multi Heap](https://docs.zephyrproject.org/latest/kernel/memory_management/shared_multi_heap.html) documentation or [Adding a Zephyr board](AddZephyrBoard.md) documentation for more details about shared multi heap.

## random numbers

They come from `sys_rand_get()`.

## logs of the containers

The output of a container is in RAM. `stream.c` makes the file descriptor that the container writes to. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of the log. With 0, there are no logs, and the containers write directly to the console.

## images

`ocre_context_pull_image()` uses the HTTP client of Zephyr, and is only there with `CONFIG_OCRE_DOWNLOAD`. With `CONFIG_OCRE_DOWNLOAD_HTTPS`, it also supports [https](ZephyrConfiguration.md#downloads-with-https), with Mbed TLS.

## working directory

It is not locked: there is only one process, and `ocre_create_context()` already refuses to use a directory twice.

## logging

`log.h` only includes the logging system of Zephyr, which has the same macros.

## config.h

`config.h` does not include anything, as Zephyr's `autoconf.h` is automatically included (by command line) to every `.c` file in Zephyr build.
