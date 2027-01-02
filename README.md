<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

![Ocre logo](ocre_logo.jpg "Ocre")

# Ocre

[![Main](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml/badge.svg)](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml)
[![OpenSSF Best Practices](https://www.bestpractices.dev/projects/9691/badge)](https://www.bestpractices.dev/projects/9691)
[![slack](https://img.shields.io/badge/slack-ocre-brightgreen.svg?logo=slack)](https://lfedge.slack.com/archives/C07F190CC3X)

**Containers for devices that are too small for Docker.**

Ocre runs your applications as containers on Linux, and on microcontrollers with [NuttX](https://nuttx.apache.org) or [Zephyr](https://zephyrproject.org). A container comes from a normal [OCI image](docs/using/Images.md#what-an-image-is), the format of Docker and Podman, so every container registry can store it. The program in the image is one of its files, such as `app.wasm`. It is compiled to [WebAssembly](https://webassembly.org), so the same image runs on every processor and on every operating system. A container can only use what you give to it.

![One image from a container registry runs with Ocre on Linux, NuttX and Zephyr. The program, app.wasm, is a file in the image.](docs/images/portable.svg)

If you know Docker, you already know the commands. They are the same on a server, on a Raspberry Pi, and in the shell of a microcontroller:

```sh
ocre pull ghcr.io/user/app:1.0
ocre run -d -n app --restart always -v data:/data ghcr.io/user/app:1.0
ocre logs -f app
```

## Why Ocre

- **Update one application, not the firmware.** Pull a new image and start it. Nothing is flashed, and the other applications keep running.
- **An error stays in its container.** A container only has its own memory. It has no files, no network and no devices, unless you allow them.
- **Develop on your computer.** The image that you tested on Linux is the one that runs on the device.
- **Use the language that you want,** if it compiles to WebAssembly with WASI, such as C, C++ or Rust.
- **It is small.** A "hello world" has 17 KB, and a complete firmware with the command line, the network, SSH and https fits in [2 MB of flash](docs/building/FlashAndMemory.md). How much memory each container needs is measured, on [NuttX](docs/building/application/NuttxConfiguration.md#how-much-is-needed) and on [Zephyr](docs/building/application/ZephyrConfiguration.md#how-much-is-needed).
- **The hardware is a file.** A timer, a pin of the board or a connection to another container is a path that the program opens. It does not need a library of Ocre:

  ```c
  int tick = open("/dev/tick", O_RDONLY);
  int led = open("/dev/led/value", O_WRONLY);
  char line[32];

  while (read(tick, line, sizeof(line)) > 0) {
      write(led, "toggle", 6);
  }
  ```

  ```sh
  ocre run --rm -D /dev/tick=timer,every=500 -D /dev/led=gpio,name=led0,out blink:1.0
  ```

  The image says that it needs a pin in `/dev/led`. Which one it is, you decide when you create the container. If you forget it, Ocre tells you what is missing. These [virtual files](docs/using/vfs/README.md) are new, and a part of them is still experimental.

Our mission is to make it as easy to develop and securely deploy apps for the billions of embedded devices in the physical world as it is in the cloud.

## What it can do

|  | [Linux](docs/building/Linux.md) | [NuttX](docs/building/Nuttx.md) | [Zephyr](docs/building/Zephyr.md) |
| --- | :---: | :---: | :---: |
| **How to run it** | | | |
| Daemon: `ocred` controls the containers, and `ocre` sends requests to it | ✅ [docs](docs/using/modes/daemon.md) | No | No |
| Daemonless: only `ocre`, which does the work itself | ✅ [docs](docs/using/modes/daemonless.md) | No | No |
| [Monolithic](docs/using/modes/monolithic.md): `ocre` and the containers in one program | No | ✅ [docs](docs/using/modes/monolithic.md#on-nuttx) | ✅ [docs](docs/using/modes/monolithic.md#on-zephyr) |
| [Library](docs/using/modes/library.md): your own application runs the containers | ✅ [docs](docs/building/application/CustomLinuxApplication.md) | ✅ [docs](docs/building/application/CustomNuttxApplication.md) | ✅ [docs](docs/building/application/CustomZephyrApplication.md) |
| [Firmware](docs/building/samples/firmware.md) that is ready to flash | No | ✅ | ✅ |
| [Packages](docs/using/Packages.md), and [Ocre in Docker and Podman](docs/using/OciImage.md) | ✅ | No | No |
| **Containers** | | | |
| Several at the same time | ✅ | ✅ | ✅ |
| Stop, kill and pause | ✅ | ✅ [^aot] | ✅ [^aot] |
| Start again after a failure | ✅ | ✅ | ✅ |
| Start when the system starts | ✅ [docs](docs/using/cli/ocre.md#start-at-boot) | ✅ [docs](docs/using/modes/monolithic.md#after-a-restart) | ✅ [docs](docs/building/samples/firmware.md#after-a-restart-of-the-device) |
| Remove in the background when it ends (`-d --rm`) | ✅ | ✅ | ✅ |
| Programs compiled ahead of time ([AOT](docs/containers/WritingContainers.md#aot-images)) | ✅ | Not tested | ✅ |
| Each one is a | Process (a thread with the library) | Thread | Thread |
| **What a container can use** | | | |
| Files, mounts and named volumes | ✅ | ✅ | ✅ |
| Network | ✅ | ✅ | ✅ |
| [Memory shared](docs/containers/WritingContainers.md#shared-heap) with other containers | ✅ | ✅ [^shared] | ✅ [^shared] |
| **[Virtual files](docs/using/vfs/README.md#the-drivers)**, some of them experimental | | | |
| Files: [`null`](docs/using/vfs/drivers/null.md), [`random`](docs/using/vfs/drivers/random.md), and [`bind`](docs/using/vfs/drivers/bind.md) for a file or a directory of the host, and on Linux and NuttX also a device | ✅ | ✅ | ✅ |
| Connections between containers: [`pipe`](docs/using/vfs/drivers/pipe.md) and [`stream`](docs/using/vfs/drivers/stream.md) | ✅ | ✅ | ✅ |
| Connections to the network: [`tcp_client`](docs/using/vfs/drivers/tcp_client.md), [`tcp_server`](docs/using/vfs/drivers/tcp_server.md) and [`net`](docs/using/vfs/drivers/net.md) | ✅ | ✅ | ✅ |
| Timers and messages: [`timer`](docs/using/vfs/drivers/timer.md), [`timerfd`](docs/using/vfs/drivers/timerfd.md) and [`messages`](docs/using/vfs/drivers/messages.md) | ✅ | ✅ | ✅ |
| A pin of the board: [`gpio`](docs/using/vfs/drivers/gpio.md) | ✅ | ✅ | ✅ |
| The registers of a device: [`mmio`](docs/using/vfs/drivers/mmio.md) | ✅ | ✅ [^option] | ✅ [^option] |
| **[Command line](docs/using/cli/ocre.md)** | | | |
| `run`, `ps`, `attach`, `images` and more | ✅ | ✅ | ✅ |
| Logs | In files (none with the library) | In RAM | In RAM |
| [Images](docs/using/Images.md) from a registry, a file or a URL | ✅ | ✅ | ✅ |
| Images can [say what they need](docs/using/Images.md#what-an-image-needs) | ✅ | ✅ | ✅ |
| Pipes and files as input and output | ✅ | ✅ | No |
| Ctrl-C and Ctrl-D | ✅ | ✅ | ✅ |
| Several terminals at the same time | ✅ | ✅ With [SSH](docs/using/RemoteShell.md#nuttx) | ✅ With [SSH](docs/using/RemoteShell.md#zephyr) |
| Manual pages (`man ocre`) | ✅ | No | No |
| **Tested on** | x86-64, Arm | Real boards, simulator, QEMU | Real boards, simulator, QEMU |

[^aot]: Except for a program that is compiled ahead of time, while it only calculates. Check [AOT images](docs/containers/WritingContainers.md#aot-images).

[^option]: It needs a build option, which the [firmware](docs/building/samples/firmware.md) sample enables.

[^shared]: It needs a build option, which the [firmware](docs/building/samples/firmware.md#features-that-are-off) sample does not enable.

Images are built, pushed and pulled as for Docker and Podman, and can have other files next to the program. But the program must be WebAssembly with WASI. Ocre does not run programs for Linux. [All the differences](docs/using/DifferencesFromDocker.md) are on one page.

## Try it

You do not need a board, only [Docker](https://docs.docker.com/engine/install/), for our images with all the tools. Get the sources first:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
```

**On Linux.** Build Ocre, and run a first container. Its image comes from a public registry:

```sh
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-linux bash
cmake -B build
make -C build -j4
cd build
alias ocre=./src/programs/daemonless/ocre
ocre run ghcr.io/project-ocre/samples/hello-world:0.9
ocre ps
```

**With NuttX.** Build the firmware for its simulator, and start it. In the shell that appears, type `ocre run ghcr.io/project-ocre/samples/hello-world:0.9`:

```sh
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-nuttx bash
src/samples/firmware/nuttx/build.sh sim /tmp/ocre
cd /tmp/ocre
firmware/nuttx
```

**With Zephyr.** Get Zephyr, build the firmware for its simulator, and start it. In the shell that appears, type `ocre run ghcr.io/project-ocre/samples/hello-world:0.9`:

```sh
docker run --rm -it --init -v "$PWD:/workspace/ocre-runtime" -w /workspace ghcr.io/project-ocre/ocre-runtime/devcontainer-zephyr bash
. /opt/zephyr-venv/bin/activate
west init -l ocre-runtime
west update
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
west build -t run
```

The [quick start](docs/using/QuickStart.md) explains these commands for [Linux](docs/using/QuickStart.md#linux), [NuttX](docs/using/QuickStart.md#nuttx) and [Zephyr](docs/using/QuickStart.md#zephyr), and how to run [your own program](docs/using/QuickStart.md#your-own-container).

To use Ocre on a computer or a Raspberry Pi, with a service that starts the containers together with the system, there are [packages](docs/using/Packages.md) for Debian, Ubuntu, Raspberry Pi OS and Fedora. You can also run [Ocre in Docker and Podman](docs/using/OciImage.md). For the boards below, each release has a [firmware](docs/building/samples/firmware.md#the-firmware-of-a-release) that is ready to flash.

## Supported boards

These boards are supported. Others can work too: check how to add one for [NuttX](docs/building/boards/AddNuttxBoard.md) or [Zephyr](docs/building/boards/AddZephyrBoard.md).

| Board | With NuttX | With Zephyr |
| --- | --- | --- |
| Simulator | [`sim`](docs/building/boards/nuttx/simulator.md) | [`native_sim/native/64`, `native_sim`](docs/building/boards/zephyr/simulator.md) |
| QEMU | [`qemu-armv7a`](docs/building/boards/nuttx/qemu.md) | [`mps2/an521/cpu0`](docs/building/boards/zephyr/qemu.md) |
| Pimoroni Pico Plus 2 W | [`pimoroni-pico-plus-2-w`](docs/building/boards/nuttx/pico_plus2_w.md) | [`pico_plus2/rp2350b/m33_0/w`](docs/building/boards/zephyr/pico_plus2_w.md) |
| Espressif ESP32-S3-DevKitC-1 | [`esp32s3-devkit`](docs/building/boards/nuttx/esp32s3_devkitc.md) | [`esp32s3_devkitc/esp32s3/procpu`](docs/building/boards/zephyr/esp32s3_devkitc.md) |
| ST B-U585I-IOT02A | No | [`b_u585i_iot02a`](docs/building/boards/zephyr/b_u585i_iot02a.md) |

## Documentation

The [documentation](docs/README.md) has everything else, in these groups:

- **[Using Ocre](docs/README.md#using-ocre)**: install it and run containers, with [all the commands](docs/using/cli/ocre.md)
- **[Virtual File System](docs/README.md#virtual-file-system)**: [files for timers, connections, pins and messages](docs/using/vfs/README.md), with a page for each driver
- **[Samples](docs/README.md#samples)**: [all of them in a table](docs/containers/samples/README.md), and a page for each one
- **[Developing containers](docs/README.md#developing-containers)**: [what a container can do](docs/containers/WritingContainers.md), and its limits
- **[Building and integrating](docs/README.md#building-and-integrating)**: build Ocre, and use it in your [Linux application](docs/building/application/CustomLinuxApplication.md), or in your firmware with [NuttX](docs/building/application/CustomNuttxApplication.md) or [Zephyr](docs/building/application/CustomZephyrApplication.md)
- **[How Ocre works](docs/README.md#how-ocre-works)**: its [architecture](docs/how-it-works/Architecture.md) and design
- **[Contributing](docs/README.md#contributing)**: [how to contribute](.github/CONTRIBUTING.md), and how to test a change

## License

Distributed under the Apache License 2.0. See [LICENSE](https://github.com/project-ocre/ocre-runtime/blob/main/LICENSE) for more information.

---

## More Info

- **[Website](https://lfedge.org/projects/ocre/)**: For a high-level overview of the Ocre project, and its goals, visit our website.
- **[Docs](https://docs.project-ocre.org/)**: For more detailed information about the Ocre runtime, visit Ocre docs.
- **[Wiki](https://lf-edge.atlassian.net/wiki/spaces/OCRE/overview?homepageId=14909442)**: For a full project overview, FAQs, project roadmap, and governance information, visit the Ocre Wiki.
- **[Slack](https://lfedge.slack.com/archives/C07F190CC3X)**: If you need support or simply want to discuss all things Ocre, head on over to our Slack channel (`#ocre`) on LFEdge's Slack org.
- **[Mailing list](https://lists.lfedge.org/g/Ocre-TSC)**: Join the Ocre Technical Steering Committee (TSC) mailing list to stay up to date with important project announcements, discussions, and meetings.
