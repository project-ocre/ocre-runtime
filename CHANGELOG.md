<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Changelog

What changes for the users of Ocre in each release. The format is the one of [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions follow [Semantic Versioning](https://semver.org/). While the first number is 0, a new minor version can break the compatibility.

If you change something that a user can notice, add a line to the section `Unreleased` in the same pull request.

## [Unreleased]

This is compared to the tag `v0.7.0`, which is the code of May 2026. No release was published for it.

### Added

- **Linux programs:** the `ocred` daemon with its `ocre` command line, and an `ocre` command line that needs no daemon. Each container has its own process, so a crash does not affect the others.
- **[Packages](docs/using/Packages.md)** for Debian, Ubuntu, Raspberry Pi OS and Fedora, with services for systemd. `ocre-server` has the daemon, which runs as its own user, and `ocre-client` has the command for it. Install only `ocre-client` to control another computer or a device. With `ocre-daemonless`, there is no daemon, and each user has their own containers.
- **[Images](docs/using/Images.md) are OCI images,** the format of Docker and Podman. `ocre pull ghcr.io/user/hello:1.0` works with every registry, on all the systems. `ocre run` and `ocre create` download an image that is not here. [Differences from Docker and Podman](docs/using/DifferencesFromDocker.md) has the details.
- **An image can say what it [needs](docs/using/Images.md#what-an-image-needs),** such as a connection to a server or a pin, and what is optional. If something is missing, the container is not created, and the message says what to add. `--no-need` switches this off.
- **[Protocols](docs/using/vfs/protocols/README.md)** say what a program can do with a virtual file. An image names one of them, and the user chooses a driver that serves it.
- **`ocre load` and `ocre save`**, for images in files. `ocre load` also takes a URL. `ocre image inspect` shows what an image has and needs, and `ocre image tag` gives it another name.
- **[`ocre-image`](docs/containers/BuildingImages.md)** in the Ocre SDK makes an image from a `.wasm` file, pushes it to a registry, and can be a registry for tests. It only needs Python. A Containerfile also works.
- **An image can have [other files](docs/containers/ImageFormat.md#files-of-an-image)** than its program, and default files for a volume.
- **[Signed images](docs/using/SignedImages.md#only-run-signed-images):** with `--only-signed-images`, or an option of the build for NuttX and Zephyr, Ocre refuses everything that no trusted key has signed. The format is the one of `cosign`, with keys of the types ECDSA P-384 and P-521. The package [`ocre-keys`](docs/using/SignedImages.md#the-keys-of-the-ocre-project) has the keys of the Ocre project.
- **`ocre login` and `ocre logout`** for private images, and a [file](docs/using/Images.md#certificates-mirrors-and-http) for the mirrors and certificates of registries.
- **[A default registry](docs/using/Images.md#a-default-registry)** for the names without one, so `ocre pull hello` can work as with Docker. Nothing is chosen until the user does it.
- **`ocre image prune`** removes the images that nobody uses.
- The [instructions of Lime1](docs/containers/BuildingImages.md#lime1).
- **[Ocre in Docker and Podman](docs/using/OciImage.md):** an OCI image with the daemon.
- **Manual pages** in the packages: `man ocre`, `man ocred`, and `man ocre-vfs` with one page for each driver of the virtual files. They are made from the documentation, so they say the same.
- **[NuttX](docs/building/Nuttx.md):** the same `ocre` command and the same library as on the other systems, a firmware for two boards, and the `mini` and `demo` samples. Containers of the same device can connect to each other with `127.0.0.1`.
- **New boards:** the Pimoroni Pico Plus 2 W ([NuttX](docs/building/boards/nuttx/pico_plus2_w.md), [Zephyr](docs/building/boards/zephyr/pico_plus2_w.md)) and the ESP32-S3-DevKitC-1 ([NuttX](docs/building/boards/nuttx/esp32s3_devkitc.md), [Zephyr](docs/building/boards/zephyr/esp32s3_devkitc.md)), both with Wi-Fi. The containers use their external memory.
- **Firmware ready to flash**, for NuttX and Zephyr. It trusts [some certificate authorities](docs/building/samples/firmware.md#the-firmware-of-a-release), so `ocre pull` works with `ghcr.io`, Docker Hub and other registries. It has an [SSH server](docs/using/RemoteShell.md), and nobody can log in until you create a user, or start the server with a password. It has [almost all the features of Ocre](docs/building/samples/firmware.md#leave-out-a-feature) that its board can use, and also runs images without a signature.
- **[Virtual files](docs/using/vfs/README.md)**, some of them experimental: with `-D PATH=DRIVER`, a container gets a timer, random numbers for keys, a pin, a connection to one server, a server on one port, a file of the host, the registers of a device, or messages and connections to other containers. It uses them like any other file, without a special library. The drivers that work like a file, a pipe or a socket are stable. For the [other ones](docs/using/vfs/README.md#stable-and-experimental), such as the random numbers, the timers and the messages, the format of the file can still change, and so can the interface to write your own driver.
- **[Pins](docs/using/vfs/drivers/gpio.md) and [registers](docs/using/vfs/drivers/mmio.md) on Linux too,** for example on a Raspberry Pi, with the same images as on NuttX and Zephyr.
- **Restart policies:** `--restart` with `no`, `on-failure[:MAX_RETRIES]`, `always` and `unless-stopped`.
- **Containers after a restart of the system:** they are still there, also on devices, and the ones with the policies `always` and `unless-stopped` start again. In your own application, this is an [option of the build](docs/building/application/ContainerLifetime.md#containers-after-a-restart).
- **Downloads with https**, also on devices, and in the simulators and QEMU to try it.
- **`ocre stop`**, which asks a container to end. A program can have a handler for `SIGTERM` to save its data. This also happens when the system shuts down.
- **`ocre pause`** and `ocre unpause` work, on all the systems.
- **`ocre logs`**, to see the output of a container.
- **`ocre attach`**, to connect a terminal to a container that is already running, also from several terminals at once. `ocre run -d -i` keeps the input of the container open for it, until Ctrl-D.
- **`--rm`**, to remove a container when it exits, also in the background.
- **Named volumes:** `-v NAME:/PATH`, `ocre volume ls` and `ocre volume rm`. A new or empty one gets the files that the image has at this path, except with `:ro`, where the container reads them from the image.
- **`-e NAME`** gives the container the value that the variable has for the `ocre` command.
- **Clear names of the processes on Linux:** `ps` shows for each one what it does, and for which container.
- **`-v` with a single file**, and with `:ro`, so that the container cannot change it.
- **The network without a special library:** a container with `-k networking` has the directory `/net`. There it opens a connection to any server, a server on any port, or UDP, as a file. Other files have the addresses of a name, and the address of each client. The driver [`net`](docs/using/vfs/drivers/net.md) explains it, and its options `connect`, `listen` and `udp` allow only a part. On NuttX and Zephyr, UDP has [limits](docs/using/vfs/drivers/net.md#udp-on-nuttx-and-zephyr). The functions for sockets still work.
- **[AOT images](docs/containers/WritingContainers.md#aot-images)**, which are compiled to native code.
- `ocre wait` tells how a container ended: exit code, error, or killed.
- **The exit status of `ocre run` and `ocre start`** is the one of the container, if it is not detached. The numbers are the same in all the modes, and they are the ones of other container engines: 125 if the container did not start, and 1 if another command failed. The list is in the [commands](docs/using/cli/ocre.md#exit-status). For your own program, `ocre_container_start_and_wait()` gives the exit status.
- **SSH in the firmware for Zephyr**, for a [shell over the network](docs/using/RemoteShell.md#zephyr). Create a key and start the server in the console first.
- The command `kernel reboot` in the firmware for Zephyr. The one for NuttX has `reboot`.
- The `ocre` command works in all the shells of Zephyr, such as SSH and MCUmgr, and answers in the one where it was typed. A container that is not detached reads what is typed there. Ctrl-C ends a command that waits for a container.
- `ocre version` tells the mode, which is `daemon`, `daemonless` or `monolithic`, and `ocre -v` shows more messages.
- **`--porcelain`** for `ocre ps`, `ocre image ls` and `ocre volume ls`: a list for scripts, with a [format that stays the same](docs/using/cli/ocre.md#output-for-programs).
- **A [control protocol](docs/how-it-works/ControlProtocol.md) of plain text for `ocred`**, on Linux and NuttX, so a client can be written in any language, or in a shell script. On NuttX, there is also a [client library](docs/building/application/ClientLibrary.md#nuttx) for other applications of the firmware, and the `ocre` command can be left out.
- **[Remote control](docs/using/RemoteControl.md):** `ocre -H tcp://HOST:PORT` controls the daemon of another computer, over SSH, or over the network with encryption and a key. `ocred -H` can be given several times, also with `tcp://`. Nothing listens in the network without this option. The firmware for NuttX and Zephyr has it too, and only listens once you have created a [file with keys](docs/using/RemoteControl.md#nuttx-and-zephyr).
- [Custom runtime engines](docs/building/application/CustomRuntime.md), with a sample.
- An [SBOM](docs/contributing/Sbom.md) for each package and each firmware: the list of everything that is in it, with the licenses.
- The documentation as a website, with an API reference.

### Changed

- **A `.wasm` file is not an image anymore.** Make one [with one command](docs/containers/BuildingImages.md#convert-a-compiled-wasm-file). `ocre pull URL` does not exist anymore: use `ocre load URL`. A container that was created before is in the status `ERROR`, and has to be created again. `-i` and `OCRE_PRELOADED_IMAGES` of the builds, and `OCRE_INPUT_FILE` of the `mini` sample, take a `.tar` file.
- **`argv[0]`** of a container is the path of the program in the image, such as `/hello.wasm`. Before, it was the path of the image on the host.
- **`ocre images`** has other columns, and `--porcelain` has two more fields. `struct ocre_image` has them too, and its member `sha256` is now `digest`.
- **`ocre_context_pull_image()`** takes the name of an image, and not a URL.
- **A custom runtime engine** gets the path of a file, and the position and the size of the program in it. It can say which platforms it runs, so that Ocre [chooses it](docs/building/application/CustomRuntime.md#register-and-select-it) for an image.
- **The exit status of `ocre_container_wait()`** has the same format as in `waitpid()`. Read it with `OCRE_WIFEXITED()` and the other macros in `ocre/container.h`.
- **The functions of the library tell why they failed.** The ones that can fail because of the user or of the system have a new last parameter, a pointer to a `struct ocre_error`. After a failure, it has a [code for the program and a text for the user](docs/building/application/OcreLibrary.md#why-something-failed). With `NULL`, they work as before. A [runtime engine](docs/building/application/CustomRuntime.md#tell-the-user-what-is-wrong) and a [driver of virtual files](docs/building/application/WritingDrivers.md#the-options) tell the reason with `ocre_error_set()`.
- **The `ocre` command says why it failed**, in one line and with the same text on all the systems, such as `Failed to create container: Container with ID 'c' already exists`. Before, the reason was often only in the log.
- **`ocre_context_create_container()`** has only these parameters: the context, the image, the ID, if it is detached, `struct ocre_container_args` with everything else, and the reason of a failure. The runtime engine and the file descriptors of the standard streams are there now, and so is the new `auto_remove`. Initialize the structure with zeros or with the names of the members. Zero always means the default.
- **A pointer to a container** is valid until the container is removed. If this can happen at any time, use the new functions `ocre_context_hold_container()` and `ocre_container_release()`.
- **`ocre_container_wait()`, `ocre_container_start_and_wait()` and `ocre_container_logs()`** have one more argument, `cancel_fd`, to [cancel the call](docs/building/application/OcreLibrary.md#cancel-a-call-that-waits). Use -1 if you do not need it.
- **The `ocre` command in your own application with Zephyr** needs a thread that has the containers: call `ocre_shell_zephyr_listen()` and `ocre_shell_zephyr_serve()` there, and `ocre_shell_zephyr()` in the command. [This page](docs/building/application/CustomZephyrApplication.md#the-ocre-command) shows how. `ocre_shell()` has a new parameter for the input and the output.
- On NuttX and Zephyr, the containers have a [lower priority](docs/using/modes/monolithic.md#priority) than the server that controls them. So one that computes all the time can be stopped.
- **The status of a container that has ended** is `OCRE_CONTAINER_STATUS_EXITED` if it ended by itself, and `OCRE_CONTAINER_STATUS_STOPPED` if it was stopped or killed. Both stay until the next start. Before, a container that had ended was `EXITED` only until somebody read its status. `ocre ps` shows `EXITED` and `STOPPED`.
- **`ocre_context_get_containers()`** calls a function for each container, with its image, its status and if it is detached. It can also give a single one.
- **The files of a container** are in the subdirectory `rootfs` of its directory.
- **The interface of the runtime engines** (`ocre/runtime/vtable.h`): `create` gets one structure, `struct ocre_runtime_create_args`, and not a list of parameters. The standard input is now a parameter of `thread_execute`, because each start of a container can have another one. The shared heap is in the structure too, and each context has its own one. The working directory and the mounts are in the list of devices. There are new functions, for example to pause a container.
- **The samples `supervisor` and `static_checks` do not exist anymore.** The programs for Linux are in `src/programs`, and the one with the shell for Zephyr is `src/samples/firmware`.
- The default build for Linux has no images. Load them with `ocre load`, or choose them with `OCRE_SDK_PRELOADED_IMAGES`.
- `CONFIG_OCRE_NETWORKING` needs `CONFIG_NET_IPV4` or `CONFIG_NET_IPV6`, instead of enabling both.
- `-v` refuses a source that does not exist, and two mounts with the same path.
- `ocre image rm` refuses to remove an image that a container uses.
- `ocre kill` waits until the container has ended.
- Zephyr 4.5.1, with [some changes](docs/contributing/ChangesInZephyr.md) that are not there yet, and a newer version of the runtime engine.
- Much less memory on Linux: the threads of the containers have smaller stacks.
- The interpreter has a stack of 64 KB for each thread of a container on Linux, in place of 8 KB, so larger programs run, for example ones in Rust that print formatted text. On the devices it is still 8 KB, and `CONFIG_OCRE_INTERPRETER_STACK_SIZE` changes it.
- On Zephyr, the [threads that the containers create](docs/building/application/ZephyrConfiguration.md#threads) are options of the build: `CONFIG_OCRE_CONTAINER_THREADS`, which is 4 by default, and `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE`. With 0, they use no RAM.

### Removed

- **The capability `ocre:api`**, with its timers, GPIO, sensors and messages. Images that use `ocre_api.h`, such as `blinky`, `publisher` and `subscriber`, do not work anymore. Compile them again with the library `ocre_api` of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk), or change them to [use virtual files](docs/containers/FromOcreApi.md). There is no replacement for the sensors. The options `CONFIG_OCRE_API`, `CONFIG_OCRE_TIMER`, `CONFIG_OCRE_GPIO`, `CONFIG_OCRE_SENSORS` and `CONFIG_OCRE_CONTAINER_MESSAGING` do not exist anymore.
- **The shared heap at a fixed address**, for the registers of a device: `CONFIG_OCRE_SHARED_HEAP_BUF_PHYSICAL`, `CONFIG_OCRE_SHARED_HEAP_BUF_VIRTUAL` and `CONFIG_OCRE_SHARED_HEAP_BUF_ADDRESS`. Use the driver [`mmio`](docs/using/vfs/drivers/mmio.md) instead.

### Fixed

- On Zephyr, a container can use several directories, and several containers can use files at the same time.
- On Zephyr, writing to an existing file replaces its content.
- `ocre pull` never leaves an incomplete image, also if the system crashes. In the firmware, it reports the errors of the server, and follows redirections.
- A container that is blocked on its input, its output or the network can be killed.
- On Linux, a container whose output nobody reads, for example because the connection to its terminal is lost, does not block `ocre ps`, `ocre stop` and `ocre kill`.
- An image that is not valid cannot crash the daemon.
- Two crashes of the firmware when containers use sockets.
- On Linux, `ocre pull` does not follow a redirection from https to http.
