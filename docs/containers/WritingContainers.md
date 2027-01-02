<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Writing containers

This page is for anyone who writes a program that runs as an Ocre container. It explains how to compile it, what it can access, and which limits it has. The same image runs on Linux, NuttX and Zephyr.

The [samples](samples/README.md#container-samples) are programs to start from. To build and run one of them step by step, check [Create and run containers](../using/CreateAndRunContainers.md).

## What is a container image

An image has files and settings. One of the files is the program. There can be [others](ImageFormat.md#files-of-an-image), such as the pages of a web server, or a second program for `--entrypoint`. The settings are, for example, the default arguments and what the program [needs](BuildingImages.md#say-what-the-program-needs) from outside. It is a normal [OCI image](ImageFormat.md), the format of Docker and Podman. Three words are easy to confuse:

| Word | What it is |
|------|------------|
| `.wasm` file | The program: what the compiler makes from your source code. It is a file in the image |
| Image | What is stored in a registry, downloaded and loaded. `ocre-image` puts the `.wasm` file, the other files and the settings into it |
| Container | What runs. Ocre creates it from an image. There can be many containers of one image |

The program must be a WebAssembly module for WASI preview 1 (`wasm32-wasi` or `wasm32-wasip1`). WASI preview 2 and the component model are not supported. Any language that can produce such a module can be used. The samples and the tests of Ocre use C.

## Build an image

With the [WASI SDK](https://github.com/WebAssembly/wasi-sdk), which is already in the [Devcontainers](../building/Devcontainers.md), one command is enough. For example, this is `hello.c`:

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

Compile it, and make an image of it with [`ocre-image`](BuildingImages.md#with-ocre-image):

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o hello.wasm hello.c
ocre-image build -t hello:1.0 -o hello.tar hello.wasm
```

Load the image, and run it:

```sh
ocre load hello.tar
ocre run -e NAME=Ocre hello:1.0 one two
```

It prints:

```text
Hello, Ocre!
Argument 1: one
Argument 2: two
```

[Building images](BuildingImages.md) explains what else an image can have, how to build it with a Containerfile, and how to push it to a registry. [Images](../using/Images.md#to-a-device) shows how to load it on a device.

With CMake, use the toolchain file of the WASI SDK, as the [Ocre SDK](https://github.com/project-ocre/ocre-sdk) does. Its [samples](samples/README.md#container-samples) are more examples.

### AOT images

A program can also be compiled to native code before it is used (AOT). It is faster, but it only runs on one type of processor. On Linux, this is always enabled. On NuttX and Zephyr, it needs `CONFIG_OCRE_WAMR_AOT=y`. It was not tested on NuttX, and with Zephyr it is not possible on the ESP32-S3.

The compiler is `wamrc`. It is a part of WAMR, the runtime engine of Ocre, and the format of its files must be the one of this version. So use the one in the `wasm-micro-runtime` directory of the repository. The options of the compiler and of the build depend on the processor. There is an [example](../building/boards/zephyr/b_u585i_iot02a.md#aot) for an Arm Cortex-M33 with Zephyr.

The compiled file goes into the image together with the normal one, so the image still runs everywhere: check [several platforms](BuildingImages.md#several-platforms).

**An AOT program is as powerful as any native program.** The checks that keep a container in its limits are in the compiled code itself, and nobody can see if they are really there. So whoever makes such an image can do everything that Ocre can do: on Linux, everything that its user may do, and on a microcontroller, everything. Only run AOT programs from an author that you trust as much as the author of any other program, and use [signatures](../using/SignedImages.md#only-run-signed-images) to be sure who it is.

If an image has an AOT program for the device, Ocre always takes it. To get the normal one, download or load the image with its platform, for example `--platform wasip1/wasm`. Some images only have `wasip1/wasm/lime1`. If the image is already on the device with its AOT program, first remove its containers and then the image.

**On NuttX and Zephyr, and in your own application on Linux, an AOT program must not calculate forever without calling the system,** for example with `sleep()`, `read()` or `write()`. There, the containers are threads, and the compiled code does not check if it has to end:

- `ocre stop` and `ocre kill` cannot end such a container. Only a restart of the device, or of your application, does.
- `ocre pause` does not suspend it. `ocre ps` shows it as paused, but it continues until its next call that can wait.

The daemon and the daemonless program on Linux do not have these limits, because each container has its own process. Programs that are not compiled like this do not have them on any system.

## Arguments, environment, input and output

- `argv[0]` is the path of the program in the image, such as `/hello.wasm`, and not the name of the container. A Wasm OCI Artifact has no such path, so there it is the [last part of the name](ImageFormat.md#settings) of the image, or `sha256` if the user has only written the digest. Your arguments start at `argv[1]`.
- The image can have default arguments. If the user gives other ones, they replace all of them.
- The container only gets the environment variables of the image, and the ones that were given to it. It does not see the ones of the host.
- The standard input, output and error work as in any other program.

Where the input and the output go depends on how the container is started:

| | Output and error | Input |
|---|---|---|
| Not detached, on Linux and NuttX | The ones of the `ocre` command, and the log | The one of the `ocre` command |
| Not detached, on Zephyr | The shell where the command was typed, and the log | [What is typed there](../using/modes/monolithic.md#input-and-output), one line at a time |
| Detached (`-d`) | Only the log. [`ocre logs`](../using/cli/ocre.md#ocre-container-logs) and [`ocre attach`](../using/cli/ocre.md#ocre-container-attach) show it | None. With `-i`, what is typed in `ocre attach` |

An application that uses the [Ocre Library](../building/application/OcreLibrary.md) takes the place of the command. It can also give its own file descriptors to a container. Without them, a detached container never reads the standard input of the application.

The details are in the pages of the modes, for [Linux](../using/modes/daemon.md#input-and-output-of-the-containers), [NuttX](../using/modes/monolithic.md#files-and-pipes) and [Zephyr](../using/modes/monolithic.md#input-and-output). On NuttX and Zephyr, the log is an option, `CONFIG_OCRE_CONTAINER_LOG_SIZE`: check it for [NuttX](../building/application/NuttxConfiguration.md#logs-of-the-containers) and for [Zephyr](../building/application/ZephyrConfiguration.md#logs-of-the-containers). Without it, a detached container also writes to the console.

## Capabilities

By default, a container can compute, read the clocks, get random numbers, and use its standard input, output and error. For keys, use the driver [`random`](../using/vfs/drivers/random.md#this-file-or-getentropy). Files, network addresses and shared memory need a capability, a mount or a [virtual file](../using/vfs/README.md):

| Capability | What it gives | NuttX and Zephyr option |
|------------|---------------|-------------------------|
| `filesystem` | A private root directory that can be written | `CONFIG_OCRE_FILESYSTEM` |
| `networking` | The [network](#network): the directory `/net`, IPv4 sockets and names (DNS) | `CONFIG_OCRE_VFS_NET`, `CONFIG_OCRE_NETWORKING` |
| `ocre:shared_heap` | A memory area that is common to all the containers that have this capability | `CONFIG_OCRE_SHARED_HEAP` |

On Linux, all of them are available.

The capability `ocre:api` does not exist anymore, and a container that asks for it is not created. [Use virtual files instead](FromOcreApi.md).

A container that asks for `ocre:shared_heap` is also not created if the build does not have it, and the message names the option. Our [firmware](../building/samples/firmware.md#features-that-are-off) does not have it. **Any other capability that does not exist, or that is not in the build, is ignored without an error.** If a container cannot open files or connect, check the spelling of its capabilities first. If the image [says that it needs](ImageFormat.md#needs) the capability, the user gets a clear message instead.

## Files

A container without the `filesystem` capability, without mounts and without [virtual files](#virtual-files) has only the files of its image: every other `open()` fails.

The [files of the image](ImageFormat.md#files-of-an-image) are there without any option, but only to read.

With `filesystem`:

- `/` is a directory that belongs to this container only. It is empty when the container is created, except for the [volumes of the image](ImageFormat.md#volumes), which have the files of the image.
- It is also the current directory, so relative paths work.
- The files are kept when the container exits, and are there when it starts again.
- They are deleted when the container is removed. With `--rm`, this is as soon as it exits. When a context of the Ocre Library is destroyed, all its containers are removed, unless they are kept (`CONFIG_OCRE_KEEP_CONTAINERS`). The [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs on Linux, and the [firmware](../building/samples/firmware.md) samples for NuttX and Zephyr, keep them until `ocre rm`.

To keep files longer, or to share them, use a mount: a directory of the host with `-v /data/shared:/data`, or a [volume](../using/cli/ocre.md#volumes) with `-v my-data:/data`.

- The source is an absolute path of the host, or the name of a volume. It can also be a single file, or a device of Linux or NuttX.
- The destination must be an absolute path without `:`, and cannot be `/`. If the program always writes in the same directory, the image can [say so](ImageFormat.md#volumes) with `VOLUME`.
- With `:ro` at the end, as in `-v my-data:/data:ro`, the container cannot change anything there. If the same directory is also inside of another mount without `:ro`, the container can change it through that one, and Ocre gives a warning.
- Each path can only be used once. Otherwise, the container is not created.
- Mounts do not need the `filesystem` capability.
- The same directory or volume can be mounted in more than one container. This is the simplest way for containers to exchange files. For messages, use the driver [`messages`](../using/vfs/drivers/messages.md), and for connections between containers, [`stream`](../using/vfs/drivers/stream.md) or [`pipe`](../using/vfs/drivers/pipe.md).
- The source must exist when the container is created. If it is gone later, the container [ends immediately, or does not start](../using/vfs/drivers/bind.md#a-directory). Ocre never creates it. Only a volume is created if it does not exist.

`filesystem` and `-v` are short forms of the driver [`bind`](../using/vfs/drivers/bind.md), which is also the reference for files, devices and errors:

| Short form | The same as |
|------------|-------------|
| `-v /srv/data:/data` | `-D /data=bind,src=/srv/data` |
| `-v /srv/data:/data:ro` | `-D /data=bind,src=/srv/data,ro` |
| `-k filesystem` | `bind` with a new directory, which belongs to the container, on `/` |

A container cannot leave these directories, not even with `..` or a symbolic link. In these directories, a symbolic link only works if its target is a relative path that stays inside. With an absolute target, `open()` fails with `ENOTCAPABLE` (error 76), even if the target is in the same directory. The links of an [image](ImageFormat.md#files-of-an-image) do not have this limit.

### Files on NuttX and Zephyr

Mounts use the paths of the file system of the device, such as `/data/shared:/data` on NuttX, and `/lfs/shared:/data` on Zephyr.

The `filesystem` capability needs `CONFIG_OCRE_FILESYSTEM`. Mounts of directories that the container can write always work. Single files, and everything with `:ro`, need [virtual files](../using/vfs/README.md), with the option `CONFIG_OCRE_VFS_BIND`. By default, none of these is enabled. The [firmware](../building/samples/firmware.md) samples have them on both systems.

Some functions for files do not exist: check the [differences between the systems](#differences-between-the-systems).

### Virtual files

Timers, connections to a server, messages to other containers and files of the host can also be [virtual files](../using/vfs/README.md). The program opens a path such as `/dev/tick`, and does not know what is behind it. What this is, is chosen when the container is created, with the option `-D`:

```c
FILE *tick = fopen("/dev/tick", "r");
char line[32];

while (fgets(line, sizeof(line), tick)) {
	/* Do something each time that the timer expires */
}
```

## Network

With the `networking` capability, the container has the directory `/net`. It only needs the usual functions for files, and no library:

| Path | What it is |
|------|------------|
| `/net/tcp/HOST:PORT` | `open()` connects to this server |
| `/net/tcp-listen/PORT` | `open()` starts a server on this port, and `accept()` returns a new file for each client |
| `/net/udp/HOST:PORT` | Datagrams to this address, and its answers. Each `read()` and `write()` is one of them |
| `/net/udp-listen/PORT` | Datagrams from everybody, and to everybody. The first line is the address |
| `/net/dns/NAME` | A text with the addresses of this name |
| `/net/sockets/N` | A text with the own address of an open file, and with the one of the other side |

The driver [`net`](../using/vfs/drivers/net.md) has the details, and an example for each of them. Its options can also [allow only a part](../using/vfs/drivers/net.md#options), with `-D /net=net` instead of the capability. If the container only needs one server or one port, use the drivers [`tcp_client`](../using/vfs/drivers/tcp_client.md) and [`tcp_server`](../using/vfs/drivers/tcp_server.md) instead of this capability. Then it cannot do anything else in the network.

On NuttX and Zephyr, `/net` needs `CONFIG_OCRE_VFS_NET`. The files for UDP also need `CONFIG_OCRE_VFS_NET_UDP`. Our firmware has both. In your own one, UDP is [not enabled by default](../using/vfs/drivers/net.md#udp-on-nuttx-and-zephyr).

### Functions for sockets

WASI preview 1 has no function to create a socket. For programs that already use sockets, there are two libraries with the usual functions: `socket()`, `bind()`, `connect()`, `getaddrinfo()` and so on. An image can only use one of them:

| Library | For | What the container needs |
|---------|-----|--------------------------|
| `ocre_socket`, of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk#sockets) | TCP, with IPv4 and IPv6. **Use this one** if you do not need UDP | The directory `/net`, with `-D /net=net` or the `networking` capability |
| `socket_wasi_ext`, of the runtime engine | UDP, and TCP. Only IPv4 | The `networking` capability |

With `ocre_socket`, the image needs no functions of the runtime engine, and you can [allow only a part](../using/vfs/drivers/net.md#options) of the network. The sample [echo-server](samples/echo-server.md) shows how to use it. The page of the Ocre SDK has what is different from other systems.

The container uses the network of the host directly: there are no private addresses and no port mapping. Two containers cannot normally listen on the same port.

#### The functions of the runtime engine

They need `CONFIG_OCRE_NETWORKING` on NuttX and Zephyr. To use them:

1. Include `wasi_socket_ext.h` after `sys/socket.h`.
2. Compile `wasi_socket_ext.c` together with your program.

Both are in `wasm-micro-runtime/core/iwasm/libraries/lib-socket`, in the repository of Ocre:

```sh
SOCKET=wasm-micro-runtime/core/iwasm/libraries/lib-socket
/opt/wasi-sdk/bin/clang -Os -I$SOCKET/inc -o client.wasm client.c $SOCKET/src/wasi/wasi_socket_ext.c
```

With the CMake files of the Ocre SDK, link to the library `socket_wasi_ext` [instead](https://github.com/project-ocre/ocre-sdk#udp).

Only IPv4 addresses are allowed here. With an IPv6 address, `bind()` and `connect()` fail with `EACCES`, even with the `networking` capability. Without the capability, they also fail with `EACCES` for IPv4.

## Shared heap

With `ocre:shared_heap`, the last part of the 32-bit address space of the container is a memory area that is common to all the containers that have this capability in the same context. For the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs, these are the ones in the same working directory. Its size is `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` on NuttX and Zephyr (64 KB by default), and 128 KB on Linux. So it starts at the address `4 GB - size`.

All the threads of a container can use it. There is no allocator: `shared_heap_malloc()` always returns `NULL`. The containers must agree on what is where, and how to synchronize. Atomic operations work, but do not use `memory.atomic.wait`: with the daemon and daemonless programs on Linux, another container cannot wake it up.

The content is not cleared when a container exits. On Linux, with the daemon and daemonless programs, it stays until the system restarts. For daemonless, systemd can also remove it when the user logs out: set `RemoveIPC=no` in `/etc/systemd/logind.conf` if containers that keep running share it with containers that start later. On NuttX and Zephyr, and in your own application, it stays until the program that runs the containers ends.

## Memory

- The memory of a container is the linear memory of WebAssembly. It is allocated when the container starts, and `malloc()` can make it grow.
- Without a limit, it can grow up to 4 GB. Set one with `-Wl,--max-memory=SIZE`. `malloc()` then returns `NULL` when it is reached. The CMake files of the Ocre SDK set 4 MB.
- Ocre adds 8 KB for an internal heap, if the module does not export `malloc()` and `free()`. Because the memory is made of pages of 64 KB, this usually costs one more page.
- The stack for C variables is part of this memory. The default of the WASI SDK is 64 KB. Change it with `-z stack-size=SIZE`.

For small devices, a container can fit in a single page of 64 KB. Ocre does not add a page in this case:

```sh
/opt/wasi-sdk/bin/clang -Os -z stack-size=8192 -Wl,--initial-memory=65536 -Wl,--max-memory=65536 -Wl,--strip-all -o small.wasm hello.c
```

On NuttX and Zephyr, growing the memory needs a new block for the new size while the old one still exists. If memory is scarce, set the initial memory to what the container needs, so that it never grows.

## Stop

`ocre stop` asks a container to end. For the program, this is the signal `SIGTERM`. If it has something to finish, such as writing a file, install a handler:

```c
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

static volatile sig_atomic_t stop;

static void handle_signal(int number)
{
	stop = 1;
}

int main(void)
{
	signal(SIGTERM, handle_signal);

	while (!stop) {
		printf("working\n");
		sleep(1);
	}

	printf("the end\n");

	return 0;
}
```

This needs three options for the compiler:

```sh
/opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -D_WASI_EMULATED_SIGNAL -lwasi-emulated-signal -Wl,--export=raise -o stop.wasm stop.c
```

Then make an image of it, as [above](#build-an-image).

This is not a signal of the operating system. WASI has no signals, so the C library emulates them inside the container:

1. Ocre interrupts the main thread of the container.
2. This thread calls `raise(SIGTERM)`, a function of the C library. Ocre can only do this because of the option `--export=raise`.
3. The C library calls the handler. The two other options add this part of it.

So it is the same on Linux, NuttX and Zephyr: the operating system does not need to have signals. These are the rules:

- The handler runs at the end of a call to the system, such as `read()`, `write()` or `sleep()`. A program that only calculates never gets the signal. `ocre stop` then kills it after 10 seconds, or after the time of its option `-t`.
- If the program is waiting in `read()`, `poll()` or `accept()`, the call fails with `EINTR`. `sleep()` returns after at most one second.
- Only the main thread gets the signal. If it waits for another thread, for example in `pthread_join()`, it does not get it until this ends.
- If the handler makes an error, such as an access outside of the memory, the exit status is 134.
- If the handler calls `abort()`, or `assert()` fails in it, the exit status is 143. The C library ends the program in the same way as without a handler, so Ocre cannot tell the two apart.
- Without a handler, or without these options, the container ends immediately. With the options, the C library also writes `Program received termination signal: Terminated`.

On Linux, the container also gets `SIGTERM` when the system shuts down, or when the daemon is stopped. Check [Signals of the operating system](../using/modes/daemonless.md#signals-of-the-operating-system). On NuttX, it gets it when [`ocred` is stopped](../using/modes/monolithic.md#ocred).

## Limits

| Limit | Value |
|-------|-------|
| Depth of the function calls | Limited by the stack of the interpreter. Each thread has one: 64 KB on Linux, and `CONFIG_OCRE_INTERPRETER_STACK_SIZE` on [NuttX](../building/application/NuttxConfiguration.md#stacks) and [Zephyr](../building/application/ZephyrConfiguration.md#stacks), which is 8 KB by default. With 8 KB, a small recursive function failed after about 90 nested calls in a test on a 64-bit processor. Avoid recursion |
| Threads | 4 for each container, plus the main one. On NuttX, each one has a stack of `CONFIG_OCRE_CONTAINER_STACK_SIZE`. On Zephyr, all the containers together also cannot have more than `CONFIG_OCRE_CONTAINER_THREADS`, which is 4 by default, each with a stack of `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE`. Check the threads on [NuttX](../building/application/NuttxConfiguration.md#threads) and [Zephyr](../building/application/ZephyrConfiguration.md#threads) |
| Open files and directories | On Linux, the limit of the process. On NuttX, the one of the program that runs the containers, such as `ocred`, for all of them together: [256](../building/application/NuttxConfiguration.md#limits). On Zephyr, [a few](../building/application/ZephyrConfiguration.md#limits) for all the containers together |
| Open [virtual files](../using/vfs/README.md) | For each container: 256 on Linux, and `CONFIG_OCRE_VFS_MAX_FILES` on NuttX and Zephyr, which is 16 by default. Then `open()` and `accept()` fail with `EMFILE` |
| CPU time, memory of the host, storage | No limit |

A container that exceeds the depth is aborted with the message `wasm operand stack overflow`.

To use threads, build for the target that supports them, and always set the maximum memory. Without it, `pthread_create()` fails:

```sh
/opt/wasi-sdk/bin/clang --target=wasm32-wasip1-threads -pthread -Wl,--max-memory=4194304 -o threads.wasm threads.c
```

On NuttX and Zephyr, the maximum memory of a container with threads is allocated when it starts, so keep it small. When there is no thread left, `pthread_create()` fails with `EAGAIN`.

## Differences between the systems

The same image runs on Linux, NuttX and Zephyr. Linux has everything on this page, but NuttX and Zephyr do not:

| Feature | On NuttX | On Zephyr |
|---------|----------|-----------|
| `time()`, `clock_gettime()` with `CLOCK_REALTIME` | Until something sets the clock of the board, the date is wrong: it begins with the one of `CONFIG_START_YEAR`, `CONFIG_START_MONTH` and `CONFIG_START_DAY`. In the simulator, it is the one of the computer | Count from the start of the board, so they do not give the date. If the board has a timer that only counts with 32 bits, they go back to 0 when it overflows, and so does `CLOCK_MONOTONIC`. This is not so for the SysTick of a Cortex-M |
| Links and symbolic links | Not supported with littlefs | Not supported |
| Time of a file, `utimensat()`, `futimens()` | As on Linux | Not supported |
| `rename()` and `unlink()` of a file that is open | As on Linux with littlefs | Fail with `EBUSY` |
| `posix_fallocate()`, `posix_fadvise()` | As on Linux | Not supported |
| Standard input | As on Linux | What is typed in the shell, with at most 127 characters in a line. Files and pipes are [not possible](../using/modes/monolithic.md#input-and-output), except with the remote control |
| Threads | As on Linux, but all of them have the same priority | A fixed number for all the containers together, and all of them have the same priority. Check the [threads on Zephyr](../building/application/ZephyrConfiguration.md#threads) |
| `SO_LINGER` | As on Linux | Not supported |
| `TCP_QUICKACK`, `TCP_FASTOPEN_CONNECT` | Not supported | Not supported |

What is not supported fails, usually with `ENOSYS`.

## How a container ends

`ocre wait` prints how the container ended:

| Reason | Value |
|--------|-------|
| `main()` returns, or `exit()` | The value that the program gives, from 0 to 255 |
| The container could not be executed, for example because a mounted directory does not exist | 127 |
| Error, such as an invalid memory access or `abort()` | 134 |
| `ocre kill`, or `ocre stop` if the program did not end in [its time](#stop) | 137 |
| `ocre stop`, if the program has no [handler](#stop) for `SIGTERM` | 143 |

A program that returns one of the last four values cannot be distinguished from these cases. The messages of Ocre say what happened.

A container that is killed, and not [stopped](#stop), cannot clean up. Write important data with `fsync()` as soon as possible.

Writing to address 0 is not an error in WebAssembly. A `NULL` pointer can silently corrupt the memory of the container, but not the one of the host. Test the program natively too, with the sanitizers of the compiler.
