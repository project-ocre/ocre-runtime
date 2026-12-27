<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre documentation

Ocre runs containers on devices that are too small for Docker. It works on microcontrollers with [Zephyr](https://zephyrproject.org) or [NuttX](https://nuttx.apache.org), and on Linux.

A container is a program compiled to [WebAssembly](https://webassembly.org). It does not depend on the processor or on the operating system, so the same image runs on all of them:

![The same container image runs with Ocre on Zephyr, on NuttX and on Linux](images/portable.svg)

## Why Ocre

The software of a small device is usually a single program, the firmware. Everybody who works on it has to use the same language and tools, and every change means to build, test and flash all of it again. An error in one part can stop the whole device.

With Ocre, the firmware has the drivers and Ocre, and each application is a container:

![Without Ocre, everything is one program. With Ocre, each application is a container that can be replaced alone.](images/firmware.svg)

- **Change one application at a time.** Download a new image and start it, without flashing the device.
- **Separate them.** A container only has its own memory. It cannot open files or use the network, unless you [allow it](WritingContainers.md#capabilities).
- **Use the language that you want,** if it compiles to WebAssembly with WASI, such as C, C++ or Rust.
- **Develop on your computer.** The container that you tested on Linux is the one that runs on the device.

On Linux, this is also for small systems where Docker needs too much memory or storage. The commands are similar, such as `ocre run`, `ocre ps` and `ocre pull`, but the images are not the same: Ocre cannot run the ones made for Docker.

## I want to try Ocre

- [OCI image](OciImage.md): the quickest way, if you have Docker or Podman
- [Install on Linux](Packages.md): packages for Debian, Ubuntu, Raspberry Pi OS and Fedora
- [Get started with Linux](GetStartedLinux.md): build it yourself
- [Get started with Zephyr](GetStartedZephyr.md)
- [Get started with NuttX](GetStartedNuttx.md)
- [Devcontainers](Devcontainers.md): an environment with all the tools already installed
- [Native build](NativeBuild.md): how to install the tools yourself

The samples:

- [mini](samples/mini.md): runs a single container
- [demo](samples/demo.md): runs a few containers, one after the other
- [firmware](samples/firmware.md): the `ocre` command line in the shell of Zephyr or NuttX
- [custom-runtime](CustomRuntime.md#the-sample): runs containers that are not WebAssembly, only on Linux

The programs:

- [daemon](programs/daemon.md): the `ocred` daemon, and its `ocre` command line, for Linux and NuttX. [Daemon for NuttX](programs/nuttx.md) has what is different there
- [daemonless](programs/daemonless.md): the `ocre` command line, without a daemon, for Linux

## I want to run my own container

- [Create and run a custom container](CreateAndRunCustomContainer.md)
- [Writing containers](WritingContainers.md): how to build an image, what a container can access, and its limits
- [Virtual files](vfs/README.md): how to give timers, connections, files, devices and messages to a container
  - [Mounting](vfs/Mounting.md): paths, options, quotes, errors and security
  - Drivers for files: [null](vfs/drivers/null.md) and [bind](vfs/drivers/bind.md)
  - Drivers for connections: [pipe](vfs/drivers/pipe.md), [stream](vfs/drivers/stream.md), [tcp_client](vfs/drivers/tcp_client.md), [tcp_server](vfs/drivers/tcp_server.md) and [net](vfs/drivers/net.md)
  - Drivers for timers and messages: [timer](vfs/drivers/timer.md), [timerfd](vfs/drivers/timerfd.md) and [messages](vfs/drivers/messages.md)
  - Drivers for hardware: [gpio](vfs/drivers/gpio.md) and [mmio](vfs/drivers/mmio.md)
  - [From ocre:api to virtual files](vfs/FromOcreApi.md), for containers that were written for older versions
- [Ocre CLI](cli/commands.md): all the commands and options
  - What is only true in one place: [ocre with the daemon](cli/daemon.md), [ocred](cli/ocred.md), [ocre without a daemon](cli/daemonless.md) and [ocre in a firmware](cli/firmware.md)

## I want to use Ocre in my application

- [Linux application](EmbeddingOcre.md)
- [Zephyr application](CustomZephyrApplication.md)
- [Custom runtime engine](CustomRuntime.md): how to run something that is not WebAssembly
- [Virtual files in the library](vfs/Library.md), and how to [write your own driver](vfs/WritingDrivers.md) for them
- [Configuration for Zephyr](ZephyrConfiguration.md): the options, the memory, and what to do if something fails
- [Architecture](Architecture.md): how the parts work together, on a microcontroller and on Linux
- [Design](Design.md): the inside of the Ocre Library, and the life of a container in it
- [State information](StateInformation.md): the files that Ocre keeps, and where

## I want to use my own board

- [Add a Zephyr board](AddZephyrBoard.md)
- Boards with their own page, for Zephyr: [b_u585i_iot02a](boards/zephyr/b_u585i_iot02a.md), [esp32s3_devkitc](boards/zephyr/esp32s3_devkitc.md), [native_sim](boards/zephyr/native_sim.md) and [pico_plus2/rp2350b/m33_0/w](boards/zephyr/pico_plus2.md)
- For NuttX: [Pico Plus 2 W](boards/nuttx/pico_plus2_w.md), [ESP32-S3-DevKitC-1](boards/nuttx/esp32s3_devkitc.md), and the [simulator and QEMU](boards/nuttx/simulator_and_qemu.md)

## I want to change Ocre

- [Contributing](../.github/CONTRIBUTING.md)
- Build system: [Linux](BuildSystemLinux.md) and [Zephyr](BuildSystemZephyr.md)
- Tests: [which ones to run](tests/README.md), [system](tests/SystemTests.md), [unit](tests/UnitTests.md), [memory leaks](tests/LeakChecks.md), [static analysis](tests/StaticAnalysis.md), [coverage](tests/CoverageReports.md), [packages](tests/PackageTests.md) and [hardware](../tests_hw/README.md)
- [Platform](Platform.md): what Ocre needs from the operating system, and how it is done on Linux, Zephyr and NuttX
- [Daemon protocol](DaemonProtocol.md): the messages between the daemon and its clients, to write a client in another language
- [How virtual files work](vfs/Internals.md): from the program in a container to the driver
- [Versioning](Versioning.md), [release procedure](Release.md) and [changelog](../CHANGELOG.md)
- [SBOM and licenses](Sbom.md): what is in the programs and in the firmware, and which licenses are accepted
- [GitHub Workflows](GithubWorkflows.md): what CI does with a pull request
- [Render the documentation](RenderDocs.md) as a website, with an API reference
