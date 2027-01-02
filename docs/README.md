<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre documentation

Ocre runs containers on devices that are too small for Docker. It works on Linux, and on microcontrollers with [NuttX](https://nuttx.apache.org) or [Zephyr](https://zephyrproject.org).

A container is created from an [OCI image](using/Images.md#what-an-image-is), as with Docker and Podman. The image usually comes from a container registry. It has the program, other files if the program needs some, and settings. The program is a file such as `app.wasm`, compiled to [WebAssembly](https://webassembly.org). It does not depend on the processor or on the operating system, so the same image runs on all of them:

![One image from a container registry runs with Ocre on Linux, NuttX and Zephyr. The program, app.wasm, is a file in the image.](images/portable.svg)

Ocre is open source, with the Apache License 2.0. The source code, the releases and the issues are on [GitHub](https://github.com/project-ocre/ocre-runtime).

## Why Ocre

The software of a small device is usually a single program, the firmware. Everybody who works on it has to use the same language and tools, and every change means to build, test and flash all of it again. An error in one part can stop the whole device.

With Ocre, the firmware has the drivers and Ocre, and each application is a container:

![Without Ocre, everything is one program. With Ocre, each application is a container that can be replaced alone.](images/firmware.svg)

- **Change one application at a time.** Pull a new image from a registry and start it, without flashing the device.
- **Separate them.** A container only has its own memory. It cannot open files or use the network, unless you [allow it](containers/WritingContainers.md#capabilities).
- **Use the language that you want,** if it compiles to WebAssembly with WASI, such as C, C++ or Rust.
- **Develop on your computer.** The container that you tested on Linux is the one that runs on the device.

On Linux, this is also for small systems where Docker needs too much memory or storage. The commands are the same, such as `ocre run`, `ocre ps` and `ocre pull`. The images have the same format and come from the same registries, but the program in them is a WebAssembly file, and not one for Linux. [Differences from Docker and Podman](using/DifferencesFromDocker.md#in-short) has all the details.

## Using Ocre

For users: install Ocre, configure it, and run containers.

- [Quick start](using/QuickStart.md): the shortest way to a running container on Linux, NuttX and Zephyr
- [Install on Linux](using/Packages.md): packages for Debian, Ubuntu, Raspberry Pi OS and Fedora
- [Ocre in Docker and Podman](using/OciImage.md): Ocre itself in a container, to try it or for a server
- [Firmware of a release](building/samples/firmware.md#the-firmware-of-a-release): ready to flash, for the boards with NuttX or Zephyr
- [Create and run containers](using/CreateAndRunContainers.md): build an image, bring it to a device or to Linux, and run it
- [Images](using/Images.md): their names, how to get them, what they need, and what to do if one is refused
- [Signed images](using/SignedImages.md): sign an image, and only run what a key of yours has signed
- [Shell over the network](using/RemoteShell.md): SSH, for a device with NuttX or Zephyr
- [Remote control](using/RemoteControl.md): the `ocre` command on your computer, for the containers of another system
- [Differences from Docker and Podman](using/DifferencesFromDocker.md): for anyone who knows one of them

### Operating modes

There are four ways to use Ocre, with the same containers and images. The first three have the same `ocre` command:

| Mode | What it is | Where |
|------|------------|-------|
| [Daemon for Linux](using/modes/daemon.md) | `ocred` controls the containers, each one has its own process, and `ocre` sends requests to `ocred` | Linux |
| [Daemonless for Linux](using/modes/daemonless.md) | Only `ocre`, which does the work itself. Each container has its own process | Linux |
| [Monolithic](using/modes/monolithic.md) | Everything is in one program, and each container is a thread | NuttX and Zephyr |
| [Library](using/modes/library.md) | Your own application runs the containers, without `ocre` | Linux, NuttX and Zephyr |

### Command reference

- [ocre](using/cli/ocre.md): the command, with everything that only one mode or system has
- [ocred](using/cli/ocred.md): the daemon for Linux
- [ocre-image](using/cli/ocre-image.md): builds images on your computer, and pushes them

The first two are also manual pages of the packages, such as `man ocre`.

## Virtual File System

With `ocre run -D`, a container gets timers, connections, files, devices and messages as files. This is everything about them:

- [Using virtual files](using/vfs/README.md): what they are, a first example, and which drivers there are
- [Mounting](using/vfs/Mounting.md): paths, options, quotes, errors and security
- [From ocre:api to virtual files](containers/FromOcreApi.md), for containers that were written for older versions
- [Virtual files in the library](building/application/VirtualFiles.md): how your application gives them to a container
- [Writing a driver](building/application/WritingDrivers.md): how your application serves virtual files itself
- [How virtual files work](how-it-works/VirtualFiles.md) inside, from the program in a container to the driver

### Drivers

One page for each driver, with its options and examples:

- Files: [null](using/vfs/drivers/null.md), [random](using/vfs/drivers/random.md) and [bind](using/vfs/drivers/bind.md)
- Connections: [pipe](using/vfs/drivers/pipe.md), [stream](using/vfs/drivers/stream.md), [tcp_client](using/vfs/drivers/tcp_client.md), [tcp_server](using/vfs/drivers/tcp_server.md) and [net](using/vfs/drivers/net.md)
- Timers and messages: [timer](using/vfs/drivers/timer.md), [timerfd](using/vfs/drivers/timerfd.md) and [messages](using/vfs/drivers/messages.md)
- Hardware: [gpio](using/vfs/drivers/gpio.md) and [mmio](using/vfs/drivers/mmio.md)

### Protocols

What a program can rely on when it uses a virtual file, whatever driver the user chooses. An image [says](containers/BuildingImages.md#say-what-the-program-needs) which ones it needs:

- [Protocols](using/vfs/protocols/README.md): the list, and what a name promises
- Files: [null](using/vfs/protocols/null.md), [random](using/vfs/protocols/random.md), [file](using/vfs/protocols/file.md), [directory](using/vfs/protocols/directory.md) and [device](using/vfs/protocols/device.md)
- Connections: [connection](using/vfs/protocols/connection.md), [server](using/vfs/protocols/server.md), [packets](using/vfs/protocols/packets.md), [packet-server](using/vfs/protocols/packet-server.md) and [network](using/vfs/protocols/network.md)
- Timers and messages: [timer](using/vfs/protocols/timer.md), [timerfd](using/vfs/protocols/timerfd.md), [topic](using/vfs/protocols/topic.md) and [topics](using/vfs/protocols/topics.md)
- Hardware: [pin](using/vfs/protocols/pin.md) and [registers](using/vfs/protocols/registers.md)

## Samples

Programs to run, to read and to change. Their images and their source code are ready to use:

- [Overview](containers/samples/README.md): all of them in a table, with what each one shows, what it needs, and where it runs

### Container samples

Programs that run in a container. They are a part of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk):

- First steps: [hello-world](containers/samples/hello-world.md), [blink](containers/samples/blink.md) and [button](containers/samples/button.md)
- Messages: [temperature-sensor](containers/samples/temperature-sensor.md), [temperature-display](containers/samples/temperature-display.md) and [messaging](containers/samples/messaging.md)
- Files: [filesystem](containers/samples/filesystem.md), [filesystem-full](containers/samples/filesystem-full.md) and [shared-filesystem](containers/samples/shared-filesystem.md)
- Network: [echo-server](containers/samples/echo-server.md), [webserver](containers/samples/webserver.md), [webserver-complex](containers/samples/webserver-complex.md), [modbus-server](containers/samples/modbus-server.md) and [log_mirror_forwarder](containers/samples/log_mirror_forwarder.md)

### Firmware samples

Programs with Ocre inside, which run containers:

- [firmware](building/samples/firmware.md): the shell with the `ocre` command for a board, with NuttX or Zephyr
- [mini](building/samples/mini.md), [demo](building/samples/demo.md) and [custom-runtime](building/samples/custom-runtime.md): small programs that show how to use the Ocre Library

## Developing containers

For developers of containers: write your own programs for them.

- [Writing containers](containers/WritingContainers.md): how to compile a program, what it can access, and its limits
- [Building images](containers/BuildingImages.md): how to make an image of the program, say what it needs, and push it to a registry
- [Image format](containers/ImageFormat.md): the specification, for anyone who writes other tools

## Building and integrating

For integrators: build Ocre, and make it a part of your own product. The [firmware samples](#firmware-samples) are a good start.

- [Devcontainers](building/Devcontainers.md): an environment with all the tools for the three systems
- [Building for Linux](building/Linux.md): the tools, the build, its options, and how it works
- [Building for NuttX](building/Nuttx.md): the same for NuttX
- [Building for Zephyr](building/Zephyr.md): the same for Zephyr
- [Flash and memory](building/FlashAndMemory.md): how much our samples need on each board, and what each part costs

The Pico Plus 2 W and the ESP32-S3-DevKitC-1 work with both systems, so you can choose. Each one has a page for [NuttX](#nuttx-boards) and one for [Zephyr](#zephyr-boards).

### NuttX boards

- [Simulator (sim)](building/boards/nuttx/simulator.md): a program for Linux, so no board is needed
- [QEMU](building/boards/nuttx/qemu.md): an emulated board with an Arm processor
- [Pico Plus 2 W](building/boards/nuttx/pico_plus2_w.md) of Pimoroni
- [ESP32-S3-DevKitC-1](building/boards/nuttx/esp32s3_devkitc.md) of Espressif
- [Add a board](building/boards/AddNuttxBoard.md): what it needs, and which files to add

### Zephyr boards

- [Simulator (native_sim)](building/boards/zephyr/simulator.md): a program for Linux, so no board is needed
- [QEMU](building/boards/zephyr/qemu.md): an emulated board with an Arm processor
- [Pico Plus 2 W](building/boards/zephyr/pico_plus2_w.md) of Pimoroni
- [ESP32-S3-DevKitC-1](building/boards/zephyr/esp32s3_devkitc.md) of Espressif
- [B-U585I-IOT02A](building/boards/zephyr/b_u585i_iot02a.md) of ST
- [Add a board](building/boards/AddZephyrBoard.md): what it needs, and which files to add

### Ocre in your application

- [Ocre Library](building/application/OcreLibrary.md): your application runs the containers. How to use it, on all the systems
- [Client library](building/application/ClientLibrary.md): your application controls the containers of `ocred`, on Linux and NuttX
- [Linux application](building/application/CustomLinuxApplication.md): how to add the library to the build
- [NuttX application](building/application/CustomNuttxApplication.md)
- [Configuration for NuttX](building/application/NuttxConfiguration.md): the options, the memory, and what to do if something fails
- [Zephyr application](building/application/CustomZephyrApplication.md)
- [Configuration for Zephyr](building/application/ZephyrConfiguration.md): the same for Zephyr
- [Containers that start again](building/application/ContainerLifetime.md), remove themselves, or stay after a restart of the device
- [Custom runtime engine](building/application/CustomRuntime.md): how to run something that is not WebAssembly

## How Ocre works

For everybody who wants to know what is inside.

- [Architecture](how-it-works/Architecture.md): how the parts work together, on a microcontroller and on Linux
- [Design](how-it-works/Design.md): the inside of the Ocre Library, and the life of a container in it
- [Platform](how-it-works/Platform.md): what Ocre needs from the operating system, and how it is done on Linux, NuttX and Zephyr
- [State information](how-it-works/StateInformation.md): the files that Ocre keeps, and where
- [Control protocol](how-it-works/ControlProtocol.md): the messages between `ocred` and the programs that control the containers, to write a client in another language

## Contributing

For contributors: change Ocre, test it, and release it.

- [Contributing](../.github/CONTRIBUTING.md): how to send a change
- [Changes in NuttX](contributing/ChangesInNuttx.md) and [Changes in Zephyr](contributing/ChangesInZephyr.md): the corrections that our builds add, until a release has them
- [GitHub workflows](contributing/GithubWorkflows.md): what CI does with a pull request
- [Versioning](contributing/Versioning.md)
- [Release procedure](contributing/Release.md) and [changelog](../CHANGELOG.md)
- [SBOM and licenses](contributing/Sbom.md): what is in the programs and in the firmware, and which licenses are accepted
- [Render the documentation](contributing/RenderDocs.md) as a website, with an API reference

### Tests

- [Test overview](contributing/tests/README.md): which tests to run for a change, and how
- [Unit tests](contributing/tests/UnitTests.md): one component at a time
- [System tests](contributing/tests/SystemTests.md): the library with real containers
- [End-to-end tests](contributing/tests/EndToEndTests.md): the `ocre` command, used as a user does
- [Package tests](contributing/tests/PackageTests.md): the packages for Linux, and the OCI image
- [Static analysis](contributing/tests/StaticAnalysis.md): looks for bugs in the code without running it
- [Leak checks](contributing/tests/LeakChecks.md): memory leaks and errors
- [Coverage reports](contributing/tests/CoverageReports.md): which lines of the code the tests execute
- [Tests on real hardware](../tests_hw/README.md)
