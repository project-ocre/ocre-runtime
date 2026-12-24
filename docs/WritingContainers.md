<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Writing containers

This document explains what a program must know to run as an Ocre container: how to build it, what it can access, and which limits it has.

To build and run one of the samples step by step, check [Create and run custom container](CreateAndRunCustomContainer.md).

## What is a container image

An image is a single WebAssembly file. There are no layers and no metadata: everything else, such as the arguments and the capabilities, is given when the container is created.

The file must be a WebAssembly module for WASI preview 1 (`wasm32-wasi` or `wasm32-wasip1`). WASI preview 2 and the component model are not supported. Any language that can produce such a module can be used. The samples and the tests of Ocre use C.

The name of the image is the name of the file in the `images` directory. It can only have lowercase letters, digits, `_`, `-` and `.`, and cannot start with `.`.

## Build an image

With the [WASI SDK](https://github.com/WebAssembly/wasi-sdk), which is already in the [Devcontainers](Devcontainers.md), one command is enough. For example, this is `hello.c`:

```c
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[])
{
	const char *name = getenv("NAME");

	printf("Hello, %s!\n", name ? name : "world");

	for (int i = 1; i < argc; i++) {
		printf("Argument %d: %s\n", i, argv[i]);
	}

	return 0;
}
```

Build it:

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o hello.wasm hello.c
```

Copy `hello.wasm` to the `images` subdirectory of the [working directory](StateInformation.md), and run it:

```sh
ocre run -e NAME=Ocre hello.wasm one two
```

It prints:

```
Hello, Ocre!
Argument 1: one
Argument 2: two
```

With CMake, use the toolchain file of the WASI SDK, as the [Ocre SDK](https://github.com/project-ocre/ocre-sdk) does. Its `generic` directory has more examples.

### AOT images

An image can also be compiled to native code before it is used (AOT). It is faster, but it only runs on one type of processor. On Zephyr, this needs `CONFIG_OCRE_WAMR_AOT=y`. On Linux, it is always enabled.

The compiler is `wamrc`, and it must come from the same version of WAMR as Ocre. There is an example for a board in [b_u585i_iot02a](boards/zephyr/b_u585i_iot02a.md#aot).

## Arguments, environment, input and output

- `argv[0]` is the path of the image on the host, not the name of the container. Your arguments start at `argv[1]`.
- The container only gets the environment variables that were given to it. It does not see the ones of the host.
- The standard input, output and error work as in any other program. Where they go depends on how the container is started. On Linux, they are the ones of the `ocre` command, except for a detached container: check the [daemon](programs/daemon.md#input-and-output-of-the-containers) and the [daemonless](programs/daemonless.md#input-and-output-of-the-containers) programs. On Zephyr, the output goes to the console, or only to the [log](ZephyrConfiguration.md#logs-of-the-containers) if the container is detached and there are logs. The input is always empty.

## Capabilities

By default, a container can compute, read the clocks, get random numbers, and use its standard input, output and error. Files, network addresses and shared memory need a capability or a mount:

| Capability | What it gives | Zephyr option |
|------------|---------------|---------------|
| `filesystem` | A private root directory that can be written | `CONFIG_OCRE_FILESYSTEM` |
| `networking` | IPv4 sockets and names (DNS) | `CONFIG_OCRE_NETWORKING` |
| `ocre:shared_heap` | A memory area that is common to all the containers that have this capability | `CONFIG_OCRE_SHARED_HEAP` |
| `ocre:api` | Deprecated: do not use it in new containers | |

On Linux, all of them are available in the Ocre Library. The [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs run each container in its own process. So they refuse `ocre:api`.

**A capability that does not exist, or that is not in the build, is ignored without an error.** If a container cannot open files or connect, check the spelling of its capabilities first.

## Files

A container without the `filesystem` capability and without mounts has no files at all: every `open()` fails.

With `filesystem`:

- `/` is a directory that belongs to this container only. It is empty when the container is created: files cannot be packed in the image.
- It is also the current directory, so relative paths work.
- The files are kept when the container exits, and are there when it starts again.
- They are deleted when the container is removed. With `--rm`, this is as soon as it exits. When a context of the Ocre Library is destroyed, all its containers are removed. The [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs keep them until `ocre rm`.

To keep files longer, or to share them, use a mount: `-v /data/shared:/data`.

- The source is a directory of the host. A single file cannot be mounted.
- Both paths must be absolute, and the destination cannot be `/`.
- A mount can always be written. There are no read-only mounts.
- Mounts do not need the `filesystem` capability.
- The same directory can be mounted in more than one container. This is the simplest way for containers to exchange data.
- If the directory does not exist, the container starts, but exits at once with an error.

A container cannot leave these directories, not even with `..` or a symbolic link.

### Files on Zephyr

Mounts use the paths of the Zephyr file system, such as `/lfs/data:/data`.

**On Zephyr, only one directory works at a time, for all the containers together.** All of them use the one that was opened last. So:

- Do not use the `filesystem` capability and a mount in the same container, and do not use more than one mount.
- Do not run two containers that use files at the same time. When the second one starts, the first one continues in the directory of the second one.

The [differences on Zephyr](#differences-on-zephyr) have more limits for files.

## Network

WASI preview 1 has no function to create a socket. WAMR adds them, with a library that has the usual names: `socket()`, `bind()`, `connect()`, `getaddrinfo()` and so on. To use it:

1. Include `wasi_socket_ext.h` after `sys/socket.h`.
2. Compile `wasi_socket_ext.c` together with your program.

Both are in `wasm-micro-runtime/core/iwasm/libraries/lib-socket`, in the repository of Ocre:

```sh
SOCKET=wasm-micro-runtime/core/iwasm/libraries/lib-socket
/opt/wasi-sdk/bin/clang -Os -I$SOCKET/inc -o client.wasm client.c $SOCKET/src/wasi/wasi_socket_ext.c
```

With the CMake files of the Ocre SDK, link to the `socket_wasi_ext` library instead. Its `generic/echo-server` example shows how.

The container uses the network of the host directly: there are no private addresses and no port mapping. Two containers cannot normally listen on the same port.

Only IPv4 addresses are allowed. With an IPv6 address, `bind()` and `connect()` fail with `EACCES`, even with the `networking` capability. Without the capability, they also fail with `EACCES` for IPv4.

## Shared heap

With `ocre:shared_heap`, the last part of the 32-bit address space of the container is a memory area that is common to all the containers that have this capability in the same context. For the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs, these are the ones in the same working directory. Its size is `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` on Zephyr (64 KB by default) and 128 KB on Linux. So it starts at the address `4 GB - size`.

There is no allocator: `shared_heap_malloc()` always returns `NULL`. The containers must agree on what is where, and how to synchronize. Atomic operations work, but do not use `memory.atomic.wait`: in the daemon and daemonless programs, another container cannot wake it up.

The content is not cleared when a container exits. With the daemon and daemonless programs, it stays until the system restarts, even if no container is using it.

## Memory

- The memory of a container is the linear memory of WebAssembly. It is allocated when the container starts, and `malloc()` can make it grow.
- Without a limit, it can grow up to 4 GB. Set one with `-Wl,--max-memory=SIZE`. `malloc()` then returns `NULL` when it is reached. The CMake files of the Ocre SDK set 4 MB.
- Ocre adds 8 KB for an internal heap, if the module does not export `malloc()` and `free()`. Because the memory is made of pages of 64 KB, this usually costs one more page.
- The stack for C variables is part of this memory. The default of the WASI SDK is 64 KB. Change it with `-z stack-size=SIZE`.

For small devices, a container can fit in a single page of 64 KB. Ocre does not add a page in this case:

```sh
/opt/wasi-sdk/bin/clang -Os -z stack-size=8192 -Wl,--initial-memory=65536 -Wl,--max-memory=65536 -Wl,--strip-all -o small.wasm hello.c
```

On Zephyr, growing the memory needs a new block for the new size while the old one still exists. If memory is scarce, set the initial memory to what the container needs, so that it never grows.

## Limits

| Limit | Value |
|-------|-------|
| Depth of the function calls | The stack of the interpreter has 8 KB, and this cannot be configured. In a test on 64-bit Linux, a small recursive function failed after about 90 nested calls. Avoid recursion |
| Threads | 4 for each container, plus the main one. On Zephyr, 4 for all the containers together, with a stack of 4 KB each |
| Open files and directories | On Zephyr, a few for all the containers together. Check [the limits](ZephyrConfiguration.md#limits). On Linux, the limit of the process |
| CPU time, memory of the host, storage | No limit |

A container that exceeds the depth is aborted with the message `wasm operand stack overflow`.

To use threads, build for the target that supports them, and always set the maximum memory. Without it, `pthread_create()` fails:

```sh
/opt/wasi-sdk/bin/clang --target=wasm32-wasip1-threads -pthread -Wl,--max-memory=4194304 -o threads.wasm threads.c
```

On Zephyr, the maximum memory of a container with threads is allocated when it starts, so keep it small.

## Differences on Zephyr

The same image runs on Linux and on Zephyr, but Zephyr does not have everything:

| Feature | On Zephyr |
|---------|-----------|
| Directories | [Only one at a time](#files-on-zephyr) |
| `time()`, `clock_gettime()` | Count the cycles of the processor since the start of the board, as if each one was a nanosecond. So they give neither the date nor the correct duration. `sleep()` works |
| `O_EXCL` and `O_TRUNC` in `open()` | Ignored: an existing file is opened as it is. So `fopen()` with `"w"` does not empty the file. Use `ftruncate()`, or remove the file first |
| `lseek()`, `ftell()` | The position changes, but the returned value is always 0 |
| Links and symbolic links | Not supported |
| Time of a file, `utimensat()`, `futimens()` | Not supported |
| `posix_fallocate()`, `posix_fadvise()` | Not supported |
| Standard input | Always at the end |
| `SO_LINGER`, `TCP_QUICKACK`, `TCP_FASTOPEN_CONNECT` | Not supported |

What is not supported fails, usually with `ENOSYS`.

## How a container ends

`ocre wait` prints how the container ended:

| Reason | Value |
|--------|-------|
| `main()` returns, or `exit()` | The value that the program gives, from 0 to 255 |
| The container could not be executed, for example because a mounted directory does not exist | 127 |
| Error, such as an invalid memory access or `abort()` | 134 |
| `ocre kill` | 137 |

A program that returns one of the last three values cannot be distinguished from these cases. The messages of Ocre say what happened.

There are no signals in WASI: a container that is killed cannot clean up. Write important data with `fsync()` as soon as possible.

Writing to address 0 is not an error in WebAssembly. A `NULL` pointer can silently corrupt the memory of the container, but not the one of the host. Test the program natively too, with the sanitizers of the compiler.
