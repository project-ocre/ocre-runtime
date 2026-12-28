<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Changelog

What changes for the users of Ocre in each release. The format is the one of [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions follow [Semantic Versioning](https://semver.org/). While the first number is 0, a new minor version can break the compatibility.

If you change something that a user can notice, add a line to the section `Unreleased` in the same pull request.

## [Unreleased]

This is compared to the code that already had the version 0.7.0 in December 2025, which was never released.

### Added

- **Linux programs:** the `ocred` daemon with its `ocre` command line, and an `ocre` command line that needs no daemon. Each container has its own process, so a crash does not affect the others.
- **[Packages](docs/Packages.md)** for Debian, Ubuntu, Raspberry Pi OS and Fedora, with services for systemd. The daemon runs as its own user, and without the daemon, each user has their own containers.
- **[OCI image](docs/OciImage.md)** with the daemon, for Docker and Podman.
- **Manual pages** in the packages: `man ocre`, `man ocred`, and `man ocre-vfs` with one page for each driver of the virtual files. They are made from the documentation, so they say the same.
- **[NuttX](docs/GetStartedNuttx.md):** the same `ocre` command and the same library as on the other systems, a firmware for two boards, and the `mini` and `demo` samples. Containers of the same device can connect to each other with `127.0.0.1`.
- **New boards:** the [Pimoroni Pico Plus 2 W](docs/boards/zephyr/pico_plus2.md) and the [ESP32-S3-DevKitC-1](docs/boards/zephyr/esp32s3_devkitc.md), both with Wi-Fi, and with Zephyr or NuttX. The containers use their external memory.
- **Firmware ready to flash**, for Zephyr and NuttX. It trusts [some certificate authorities](docs/samples/firmware.md#the-firmware-of-a-release), so `ocre pull` can download from GitHub and other large services.
- **[Virtual files](docs/vfs/README.md)**, some of them experimental: with `-D PATH=DRIVER`, a container gets a timer, a pin, a connection to one server, a server on one port, a file of the host, the registers of a device, or messages and connections to other containers. It uses them like any other file, without a special library. The drivers that work like a file, a pipe or a socket are stable. For the [other ones](docs/vfs/README.md#stable-and-experimental), such as the timers and the messages, the format of the file can still change, and so can the interface to write your own driver.
- **Restart policies:** `--restart` with `no`, `on-failure[:MAX_RETRIES]`, `always` and `unless-stopped`.
- **Containers after a restart of the system:** they are still there, also on devices, and the ones with the policies `always` and `unless-stopped` start again. In your own application, enable `CONFIG_OCRE_KEEP_CONTAINERS`.
- **`ocre pull` with https**, also on devices.
- **`ocre stop`**, which asks a container to end. A program can have a handler for `SIGTERM` to save its data. This also happens when the system shuts down.
- **`ocre pause`** and `ocre unpause` work, on all the systems.
- **`ocre logs`**, to see the output of a container.
- **`ocre attach`**, to connect a terminal to a container that is already running, also from several terminals at once. `ocre run -d -i` keeps the input of the container open for it, until Ctrl-D.
- **`--rm`**, to remove a container when it exits, also in the background.
- **Named volumes:** `-v NAME:/PATH`, `ocre volume ls` and `ocre volume rm`.
- **`-v` with a single file**, and with `:ro`, so that the container cannot change it.
- **The network without a special library:** a container with `-k networking` has the directory `/net`. There it opens a connection to any server, or a server on any port, as a file. The driver [`net`](docs/vfs/drivers/net.md) explains it. The functions for sockets still work.
- **[AOT images](docs/WritingContainers.md#aot-images)**, which are compiled to native code.
- `ocre wait` tells how a container ended: exit code, error, or killed.
- **The exit status of `ocre run` and `ocre start`** is the one of the container, if it is not detached. The numbers are the same in all the programs, and they are the ones of other container engines: 125 if the container did not start, and 1 if another command failed. The list is in the [commands](docs/cli/commands.md#exit-status). For your own program, `ocre_container_start_and_wait()` gives the exit status.
- **SSH in the firmware for Zephyr**, for a shell over the network. Create a key and start the server in the console first.
- The `ocre` command works in all the shells of Zephyr, such as SSH and MCUmgr, and answers in the one where it was typed. Ctrl-C ends a command that waits for a container.
- `ocre version` tells if this is the daemon, daemonless or the firmware, and `ocre -v` shows more messages.
- **`--porcelain`** for `ocre ps`, `ocre image ls` and `ocre volume ls`: a list for scripts, with a [format that stays the same](docs/cli/commands.md#output-for-programs).
- **A [protocol](docs/DaemonProtocol.md) of plain text for the daemon**, on Linux and NuttX, so a client can be written in any language, or in a shell script. On NuttX, there is also a [client library](docs/programs/nuttx.md#client-library) for other applications of the firmware, and the `ocre` command can be left out.
- [Custom runtime engines](docs/CustomRuntime.md), with a sample.
- An [SBOM](docs/Sbom.md) for each package and each firmware: the list of everything that is in it, with the licenses.
- The documentation as a website, with an API reference.

### Changed

- **The exit status of `ocre_container_wait()`** has the same format as in `waitpid()`. Read it with `OCRE_WIFEXITED()` and the other macros in `ocre/container.h`.
- **The functions of the library tell why they failed.** The ones that can fail because of the user or of the system have a new last parameter, a pointer to a `struct ocre_error`. After a failure, it has a [code for the program and a text for the user](docs/EmbeddingOcre.md#why-something-failed). With `NULL`, they work as before. A [runtime engine](docs/CustomRuntime.md#tell-the-user-what-is-wrong) and a [driver of virtual files](docs/vfs/WritingDrivers.md#the-options) tell the reason with `ocre_error_set()`.
- **The `ocre` command says why it failed**, in one line and with the same text on all the systems, such as `Failed to create container: Container with ID 'c' already exists`. Before, the reason was often only in the log.
- **`ocre_container_wait()`** has a new parameter `cancel_fd`: a file descriptor that ends the wait, and the container goes on. Use -1 if you do not need it. `ocre_container_start_and_wait()` and `ocre_container_logs()` have it too.
- **`OCRE_CONTAINER_STATUS_EXITED`** means that the container ended by itself, and `OCRE_CONTAINER_STATUS_STOPPED` that it was stopped or killed. Both stay until the next start. Before, a container that had ended was `EXITED` only until somebody read its status.
- **`ocre_context_create_container()`** has only these parameters: the context, the image, the ID, if it is detached, `struct ocre_container_args` with everything else, and the reason of a failure. The runtime engine and the file descriptors of the standard streams are there now, and so is the new `auto_remove`. Initialize the structure with zeros or with the names of the members. Zero always means the default.
- **A pointer to a container** is valid until the container is removed. If this can happen at any time, use the new functions `ocre_context_hold_container()` and `ocre_container_release()`.
- **`ocre_context_get_containers()`** calls a function for each container, with its image, its status and if it is detached. It can also give a single one.
- **The files of a container** are in the subdirectory `rootfs` of its directory.
- **The interface of the runtime engines** (`ocre/runtime/vtable.h`): `create` gets one structure, `struct ocre_runtime_create_args`, instead of a list of parameters. The standard input is now a parameter of `thread_execute`, because each start of a container can have another one. The shared heap is in the structure too, and each context has its own one. The working directory and the mounts are in the list of devices. There are new functions, for example to pause a container.
- **The samples `supervisor` and `static_checks` do not exist anymore.** The programs for Linux are in `src/programs`, and the one with the shell for Zephyr is `src/samples/firmware`.
- The default build for Linux has no container images. Download them, or choose them with `OCRE_SDK_PRELOADED_IMAGES`.
- `CONFIG_OCRE_NETWORKING` needs `CONFIG_NET_IPV4` or `CONFIG_NET_IPV6`, instead of enabling both.
- `-v` refuses a source that does not exist, and two mounts with the same path.
- `ocre image rm` refuses to remove an image that a container uses.
- `ocre kill` waits until the container has ended.
- Zephyr 4.5.1, with [two changes](docs/BuildSystemZephyr.md#changes-in-zephyr) that are not there yet, and a newer version of the runtime engine.
- Much less memory on Linux: the threads of the containers have smaller stacks.
- On Zephyr, the [threads that the containers create](docs/ZephyrConfiguration.md#threads) are options of the build: `CONFIG_OCRE_CONTAINER_THREADS`, which is 4 by default, and `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE`. With 0, they use no RAM.

### Removed

- **The capability `ocre:api`**, with its timers, GPIO, sensors and messages. Images that use `ocre_api.h`, such as `blinky`, `publisher` and `subscriber`, do not work anymore. Compile them again with the library `ocre_api` of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk), or change them to [use virtual files](docs/vfs/FromOcreApi.md). There is no replacement for the sensors yet. The options `CONFIG_OCRE_API`, `CONFIG_OCRE_TIMER`, `CONFIG_OCRE_GPIO`, `CONFIG_OCRE_SENSORS` and `CONFIG_OCRE_CONTAINER_MESSAGING` do not exist anymore.
- **The shared heap at a fixed address**, for the registers of a device: `CONFIG_OCRE_SHARED_HEAP_BUF_PHYSICAL`, `CONFIG_OCRE_SHARED_HEAP_BUF_VIRTUAL` and `CONFIG_OCRE_SHARED_HEAP_BUF_ADDRESS`. Use the driver [`mmio`](docs/vfs/drivers/mmio.md) instead.

### Fixed

- On Zephyr, a container can use several directories, and several containers can use files at the same time.
- On Zephyr, writing to an existing file replaces its content.
- `ocre pull` never leaves an incomplete image, also if the system crashes. In the firmware, it reports the errors of the server, and follows redirections.
- A container that is blocked on its input, its output or the network can be killed.
- On Linux, a container whose output nobody reads, for example because the connection to its terminal is lost, does not block `ocre ps`, `ocre stop` and `ocre kill`.
- An image that is not valid cannot crash the daemon.
- Two crashes of the firmware when containers use sockets.
- On Linux, `ocre pull` does not follow a redirection from https to http.
