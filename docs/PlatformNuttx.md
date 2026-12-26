<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# NuttX Platform

This page describes how Ocre does [what it needs from the system](Platform.md) on NuttX. It is for who changes Ocre.

[Apache NuttX](https://nuttx.apache.org) is close to POSIX, so most of the files are the ones of the [POSIX platform](PlatformPosix.md). What is different is in `src/platform/nuttx`. [Get started with NuttX](GetStartedNuttx.md) explains how to build it.

Only the flat build of NuttX is supported (`CONFIG_BUILD_FLAT`), where the applications and the system are one program.

## Programs

In a flat build, all the programs have the same variables, but each one has its own threads and file descriptors. This has consequences:

- Only one program can use the Ocre Library at a time.
- The containers are threads of the program that started them. When it exits, they end too, and their memory is not released. So call `ocre_deinitialize()` before.
- There is no `fork()`, so the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs for Linux, which start a process for each container, do not work. NuttX has [its own `ocred`](programs/nuttx.md), where the containers are threads.

## runtime engine

WAMR, the runtime engine, supports NuttX. Ocre builds the version of its own submodule, with the options that the containers need. The WAMR package of the NuttX applications (`CONFIG_INTERPRETERS_WAMR`) has other options, and cannot be used at the same time.

The runtime engine stops a container that is blocked with the signal `SIGUSR1`. It installs the handler only once after the boot, but NuttX removes it when the program exits. `blocking_op.c` installs it each time that Ocre is initialized. Without it, the next program could not stop its containers.

## stack of the containers

`CONFIG_OCRE_CONTAINER_STACK_SIZE` is the size of the stack of each thread of a container. The default is 8 KB, and 64 KB in the simulator, where the system also uses it for the functions of the computer.

A container that waits to start again because of its [restart policy](cli/commands.md#container-create) keeps one stack. When such a container ends, or one that was created with `-d` and `--rm`, it uses a second stack for a moment, if there is memory for it.

## container loading

We use `open(2)`, `malloc(3)` and `read(2)`, as on Zephyr.

Check the files in `src/platform/posix/file_alloc_read.c` for implementation.

## user memory

These are implemented as `malloc(3)`, `realloc(3)` and `free(3)`. If the board has external RAM, NuttX can add it to the heap.

## random numbers

`getrandom(2)` reads `/dev/urandom`. If NuttX has a driver for the hardware generator of the chip, the numbers come from it. **Otherwise, they are the same after each boot,** also for the containers, so do not use them for keys. The simulator and QEMU have no generator.

## logs of the containers

The output of a container is in RAM, as on Zephyr. `stream.c` makes the file descriptor that the container writes to, in the same way as NuttX does for `eventfd()`. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of the log. With 0, there are no logs, and the containers write directly to the console.

## images

`ocre_context_pull_image()` uses the web client of the NuttX applications, and is only there with `CONFIG_NETUTILS_WEBCLIENT`. With `CONFIG_OCRE_DOWNLOAD_HTTPS`, it also supports [https](GetStartedNuttx.md#downloads-with-https), with Mbed TLS. The name of the host, the path, and each line of the answer have a maximum length: check `CONFIG_WEBCLIENT_MAXHOSTNAME`, `CONFIG_WEBCLIENT_MAXFILENAME` and `CONFIG_WEBCLIENT_MAXHTTPLINE`. Their defaults are small, so set them if your server redirects to another one.

## virtual files

The driver [`gpio`](vfs/drivers/gpio.md) uses the pins that the board registers as devices in `/dev` (`gpio.c`). The drivers for the network cannot use only one network interface (`socket.c`), because a TCP server of NuttX gets the connections of all of them.

## working directory

It is locked with `flock(2)`, as on Linux, which needs `CONFIG_FS_LOCK_BUCKET_SIZE`.

## logging

It is the same as in the POSIX platform: the messages go to `stderr`. `CONFIG_OCRE_LOG_LEVEL` chooses the ones that are in the build, and `CONFIG_OCRE_LOG_LEVEL_DEFAULT` the ones that are shown.

## config.h

It includes `nuttx/config.h`, where NuttX writes its configuration. The options of Ocre are in the `Kconfig` file of the `system/ocre` application.
