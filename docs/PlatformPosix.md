<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# POSIX Platform

This page describes how Ocre does [what it needs from the system](Platform.md) on Linux. It is for who changes Ocre. The code is in `src/platform/posix`, and [NuttX](PlatformNuttx.md) uses most of it too.

In Linux, pthreads are enabled by compiling with `-pthread` and linking with `-lpthread`. This might not be required for other POSIX platforms. The required build flags are automatically selected by the cmake build system.

## runtime engine

WAMR, the runtime engine, supports most POSIX operating systems, including Linux. Its code for them is not a part of Ocre.

Check the [WAMR porting guide](https://github.com/bytecodealliance/wasm-micro-runtime/blob/main/doc/port_wamr.md) for what it needs from a system.

## stack of the containers

The runtime engine writes to the whole stack of each thread that runs a container, to be sure that it is available. So all of it is really used, and it matters that it is not larger than needed: with the usual default of 8 MB, each container would use 8 MB more.

`CONFIG_OCRE_CONTAINER_STACK_SIZE`, in `config.h`, sets the size of these stacks. It is 256 KB, and 4 more pages that cannot be used because they detect when the stack is full. The comment there tells how much was measured. If it is not defined, the containers have the default size of the system.

The calls inside of an interpreted container do not use this stack, but the 8 KB operand stack of the runtime engine. The ones of a container compiled ahead of time do. In both cases, a container with too many nested calls is aborted, and its exit status is not zero.

## container loading

For loading the container into the memory, we use `mmap(2)` by default. This is the recommended way as this can provide XIP functionality.

We also provide other alternative implementations in case the system does not support `mmap(2)`:

- Using POSIX syscalls
- Using file streams

Check `file_mmap.c`, `file_alloc_read.c` and `file_alloc_fread.c` in `src/platform/posix`.

## user memory

Since in POSIX or Linux there is no standard tiered memory API, these are implemented as `malloc(3)`, `realloc(3)` and `free(3)`.

## random numbers

They come from `getrandom(2)`.

## working directory

It is locked with `flock(2)`, on the file `.lock` in it.

## logging

`LOG_MODULE_REGISTER(module, ...)` and `LOG_MODULE_DECLARE(module, ...)` will just define some `static const` variable with the module name; while the `LOG_*(fmt, ...)` macros will use `fprintf(3)` to log the message to `stderr`. `CONFIG_OCRE_LOG_LEVEL` chooses the messages that are in the build, and `CONFIG_OCRE_LOG_LEVEL_DEFAULT` the ones that are shown.

## config.h

`CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` is set to `src/ocre/var/lib/ocre`, or to `/var/lib/ocre` for the [packages](Packages.md). There, the daemonless program uses a directory of the user instead.

The other options are also defined in this file. Since in Linux the memory impact of these features is negligible, everything that works on Linux is enabled. The drivers `gpio` and `mmio` of the [virtual files](vfs/README.md#the-drivers) are not.
