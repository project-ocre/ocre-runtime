<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre Runtime platform requirements

This page is for who wants to run Ocre on another operating system, or to change how it uses the current ones. It lists what Ocre needs from the system, and the functions that each platform must provide. The code is in `src/platform`, and the headers of these functions in `src/platform/include/ocre/platform`.

Ocre targets a POSIX-like operating system and makes heavy use of the POSIX API.

Each container runs in a thread that is created with `pthread(3)`.

The API of the Ocre Library can be used from several threads at the same time. This needs `pthread_mutex(3)` and `pthread_cond(3)`.

Ocre itself does not use `pthread_kill(3)`, because it is not reliable on all the systems.

This subset of the POSIX API is available in most modern RTOS.

## Runtime engine

The built-in runtime engine uses the WebAssembly Micro Runtime (WAMR) to run the containers. WAMR has its own code for each operating system, which is not a part of Ocre.

Check the [WAMR porting guide](https://github.com/bytecodealliance/wasm-micro-runtime/blob/main/doc/port_wamr.md) for what it needs from a system.

## Container loading

Each platform decides how an image is loaded into the memory.

The following functions must be available in the platform:

- `void *ocre_platform_load_file(const char *path, size_t *size)`: should make the contents of the file specified in `path` available in a linear memory. This is usually implemented as `mmap(2)` or `open(2)` then `malloc(3)` and `read(2)`
- `int ocre_platform_unload_file(void *buffer, size_t size)`: should release whatever was acquired by `ocre_platform_load_file`. This is usually implemented as `munmap(2)` or `free(3)`

Check `file_mmap.c`, `file_alloc_read.c` and `file_alloc_fread.c` in `src/platform/posix` for reference implementations.

## User memory

The memory of the images and of the containers can be allocated in another way than the rest, depending on the platform. For example, it can be in an external RAM.

The following functions must be available in the platform:

- `void *ocre_platform_malloc(size_t size)`: should allocate memory of the specified size. This is usually implemented as `malloc(3)`
- `void ocre_platform_free(void *p)`: should release the memory allocated by `ocre_platform_malloc`. This is usually implemented as `free(3)`
- `void *ocre_platform_realloc(void *p, size_t size)`: should reallocate the memory allocated by `ocre_platform_malloc`. This is usually implemented as `realloc(3)`

Check the files in `src/platform/*/memory.c` for reference implementations.

## Random numbers

They are used for the containers that are created without a name. The following function must be available in the platform:

- `int ocre_platform_random(void *buffer, size_t size)`: should fill the buffer with random numbers, and return 0. This is usually implemented as `getrandom(2)`. If the numbers are the same after each boot, Ocre still works.

Check the files in `src/platform/*/random.c` for reference implementations.

## Other functions

Each of these headers is in `src/platform/include/ocre/platform`, and its comments describe the functions:

| Header | Functions | What they are for |
|--------|-----------|-------------------|
| `lock.h` | `ocre_platform_lock_directory()`, `ocre_platform_unlock_directory()` | Only one process at a time can have a context in a [working directory](StateInformation.md). On a system with a single process, such as Zephyr, they do nothing |
| `lstat.h` | `ocre_platform_lstat()` | As `lstat(2)`. On a system without symbolic links, it is `stat(2)` |
| `path.h` | `ocre_platform_absolute_path()` | The absolute path of a file or directory. On a system without a current directory, it only copies the path |
| `access.h` | `ocre_platform_may_read_directory()` | Tells if the user of this process can read the source of a mount. On a system without users, it is always true |
| `download.h` | `ocre_platform_download_file()` | Downloads an image, for `ocre_context_pull_image()`. It is in its own library, because not all the programs need it |
| `stream.h` | `ocre_platform_open_stream()` | A file descriptor that calls functions, for the logs of the containers in RAM. Only on Zephyr and NuttX |
| `event.h` | `ocre_platform_event_create()`, `ocre_platform_event_raise()`, `ocre_platform_event_drain()` | A file descriptor that wakes up a thread in `poll()`, for the [virtual files](vfs/Internals.md). This header is not in the same directory: each platform has its own, such as `src/platform/zephyr/include/ocre/platform/event.h` |
| `socket.h` | `ocre_platform_bind_to_interface()`, `ocre_platform_keep_alive()` | For the drivers of the virtual files for the network |
| `gpio.h` | `ocre_platform_gpio_open()` and others | The pins of the board, for the driver [`gpio`](vfs/drivers/gpio.md). Not on Linux |

## Logging system

Logging API is inspired by Zephyr's logging API. This requires the following macros to be defined and used by every module that uses logging:

- `LOG_MODULE_REGISTER(module, ...)`: should register the module with the logging system
- `LOG_MODULE_DECLARE(module, ...)`: should declare the module with the logging system

In Zephyr, these two macros are different. Ocre only expects that each source file uses one of them exactly once. It defines the name of the module, which is a part of each message.

Also, the following macros or functions should be defined:

- `LOG_ERR(fmt, ...)`: should log an error message
- `LOG_WRN(fmt, ...)`: should log a warning message
- `LOG_INF(fmt, ...)`: should log an informational message
- `LOG_DBG(fmt, ...)`: should log a debug message

These functions are expected to behave like `printf(3)`.

Check Zephyr's [Logging](https://docs.zephyrproject.org/latest/services/logging/index.html) documentation for more information.

## config.h

Each platform has this file, `ocre/platform/config.h`. It must define, or include a file that defines, the following macro:

- `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`: the default [working directory](StateInformation.md) of Ocre. It is `src/ocre/var/lib/ocre` in a build for Linux, `/var/lib/ocre` in the packages for Linux, `/lfs/ocre` on Zephyr and `/data/ocre` on NuttX.

The other options of Ocre, such as `CONFIG_OCRE_FILESYSTEM`, are defined here as well, or come from the configuration of the system: `autoconf.h` on Zephyr, and `nuttx/config.h` on NuttX.

## Current Platform list:

Ocre currently supports the following platforms:

- [POSIX](PlatformPosix.md)
- [Zephyr](PlatformZephyr.md)
- [NuttX](PlatformNuttx.md)

Please refer to the platform-specific documentation for more information about their implementation.
