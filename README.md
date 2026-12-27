<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

![Ocre logo](ocre_logo.jpg "Ocre")

# Ocre

[![Main](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml/badge.svg)](https://github.com/project-ocre/ocre-runtime/actions/workflows/main.yml)
[![OpenSSF Best Practices](https://www.bestpractices.dev/projects/9691/badge)](https://www.bestpractices.dev/projects/9691)
[![slack](https://img.shields.io/badge/slack-ocre-brightgreen.svg?logo=slack)](https://lfedge.slack.com/archives/C07F190CC3X)

**Containers for devices that are too small for Docker.**

Ocre runs your applications as containers on microcontrollers with [Zephyr](https://zephyrproject.org) or [NuttX](https://nuttx.apache.org), and on Linux. A container is a [WebAssembly](https://webassembly.org) program: one small file that runs on every processor and on every operating system, and that can only use what you give to it.

![The same container image runs with Ocre on Zephyr, on NuttX and on Linux](docs/images/portable.svg)

If you know Docker, you already know the commands. They are the same on a server, on a Raspberry Pi, and in the shell of a microcontroller:

```sh
ocre pull https://example.com/app.wasm
ocre run -d -n app --restart always -v data:/data app.wasm
ocre logs -f app
```

## Why Ocre

- **Update one application, not the firmware.** Download a new image and start it. Nothing is flashed, and the other applications keep running.
- **An error stays in its container.** A container only has its own memory. It has no files, no network and no devices, unless you allow them.
- **Develop on your computer.** The container that you tested on Linux is the same file that runs on the device.
- **Use the language that you want,** if it compiles to WebAssembly with WASI, such as C, C++ or Rust.
- **It is small.** The image of a "hello world" has 17 KB, and a complete firmware with the command line, the network and https fits in 800 KB of flash. [How much memory](docs/ZephyrConfiguration.md#how-much-is-needed) each container needs is measured.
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
  ocre run -D /dev/tick=timer,every=500 -D /dev/led=gpio,name=led0,out blink.wasm
  ```

  Which pin is behind `/dev/led` is decided when the container is created, and not in the image. These [virtual files](docs/vfs/README.md) are new, and a part of them is still experimental.

Our mission is to make it as easy to develop and securely deploy apps for the billions of embedded devices in the physical world as it is in the cloud.

## What it can do

|  | [Linux](docs/GetStartedLinux.md) | [Zephyr](docs/GetStartedZephyr.md) | [NuttX](docs/GetStartedNuttx.md) |
| --- | :---: | :---: | :---: |
| **How to run it** | | | |
| Daemon: `ocred` runs the containers, and `ocre` controls it | ✅ [docs](docs/programs/daemon.md) | No | ✅ [docs](docs/programs/nuttx.md) |
| Daemonless: only `ocre` | ✅ [docs](docs/programs/daemonless.md) | No | Not yet |
| Firmware: everything in one program, with `ocre` in its shell | No | ✅ [docs](docs/samples/firmware.md) | With the daemon |
| Library in your own application | ✅ [docs](docs/EmbeddingOcre.md) | ✅ [docs](docs/CustomZephyrApplication.md) | ✅ [docs](docs/GetStartedNuttx.md) |
| Packages and OCI image | ✅ [docs](docs/Packages.md) | No | No |
| **Containers** | | | |
| Several at the same time | ✅ | ✅ | ✅ |
| Stop, kill and pause | ✅ | ✅ [^aot] | ✅ [^aot] |
| Start again after a failure | ✅ | ✅ | ✅ |
| Start when the system starts | ✅ [docs](docs/cli/commands.md#start-at-boot) | ✅ [docs](docs/samples/firmware.md#after-a-restart-of-the-device) | ✅ [docs](docs/programs/nuttx.md#after-a-restart) |
| Remove in the background when it ends (`-d --rm`) | ✅ | ✅ | ✅ |
| Images compiled ahead of time ([AOT](docs/WritingContainers.md#aot-images)) | ✅ | ✅ | Not tested |
| Each one is a | Process | Thread | Thread |
| **What a container can use** | | | |
| Files, mounts and named volumes | ✅ | ✅ | ✅ |
| Network | ✅ | ✅ | ✅ |
| [Memory shared](docs/WritingContainers.md#shared-heap) with other containers | ✅ | ✅ | ✅ |
| **[Virtual files](docs/vfs/README.md#the-drivers)**, some of them experimental | | | |
| Files: [`null`](docs/vfs/drivers/null.md), and [`bind`](docs/vfs/drivers/bind.md) for a file, a directory or a device of the host | ✅ | ✅ | ✅ |
| Connections between containers: [`pipe`](docs/vfs/drivers/pipe.md) and [`stream`](docs/vfs/drivers/stream.md) | ✅ | ✅ | ✅ |
| Connections to the network: [`tcp_client`](docs/vfs/drivers/tcp_client.md), [`tcp_server`](docs/vfs/drivers/tcp_server.md) and [`net`](docs/vfs/drivers/net.md) | ✅ | ✅ | ✅ |
| Timers and messages: [`timer`](docs/vfs/drivers/timer.md), [`timerfd`](docs/vfs/drivers/timerfd.md) and [`messages`](docs/vfs/drivers/messages.md) | ✅ | ✅ | ✅ |
| A pin of the board: [`gpio`](docs/vfs/drivers/gpio.md) | No | ✅ | ✅ |
| The registers of a device: [`mmio`](docs/vfs/drivers/mmio.md) | No | ✅ | ✅ |
| **[Command line](docs/cli/commands.md)** | | | |
| `run`, `ps`, `attach`, `images` and more | ✅ | ✅ | ✅ |
| Logs | In files | In RAM | In RAM |
| Download images | `http`, `https` | `http`, `https` | `http`, `https` |
| Pipes and files as input and output | ✅ | No | ✅ |
| Several terminals at the same time | ✅ | ✅ | ✅ |
| Manual pages (`man ocre`) | ✅ | No | No |
| **Tested on** | x86-64, Arm | Real boards, simulator, QEMU | Real boards, simulator, QEMU |

[^aot]: Except for an image that is compiled ahead of time, while it only calculates. Check [AOT images](docs/WritingContainers.md#aot-images).

Ocre cannot run the images made for Docker: a container of Ocre is a WebAssembly program with WASI.

## Try it on Linux

You need [Docker](https://docs.docker.com/engine/install/), or the [tools on your computer](docs/NativeBuild.md). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-linux bash
```

Build Ocre, together with an image for a first container:

```sh
cmake -B build -DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm
make -C build -j4
cd build
alias ocre=./src/programs/daemonless/ocre
```

And run it:

```sh
ocre run hello-world.wasm
ocre ps
ocre images
```

Next: [write your own container](docs/CreateAndRunCustomContainer.md), or read about [all the commands](docs/cli/commands.md).

To use Ocre on a computer or a Raspberry Pi, with a service that starts the containers together with the system, there are [packages](docs/Packages.md) for Debian, Ubuntu, Raspberry Pi OS and Fedora. There is also an [OCI image](docs/OciImage.md) with Ocre inside, for Docker and Podman.

## Try it on Zephyr

This runs the firmware in the simulator of Zephyr, so you do not need a board. [Set up the tools](docs/GetStartedZephyr.md) first, and then, in the workspace:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm
west build -t run
```

In the shell that appears:

```
ocre:~$ ocre run hello-world.wasm
```

## Try it on NuttX

This runs the firmware in the simulator of NuttX, so you do not need a board. You need Docker, or a Linux computer with [the tools](docs/GetStartedNuttx.md#tools). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-nuttx bash
```

Build the firmware, together with an image for a first container, and start it:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world sim /tmp/ocre
cd /tmp/ocre
firmware/nuttx
```

In the shell that appears:

```
nsh> ocre run hello-world.wasm
nsh> poweroff
```

The flash of the simulator is the file `flash.bin` in this directory. So the images and the containers are still there when you start it again.

## Supported boards

These boards are supported. Others can work too: check how to add one for [Zephyr](docs/AddZephyrBoard.md) or [NuttX](docs/samples/firmware.md#nuttx).

| Board | With Zephyr | With NuttX |
| --- | --- | --- |
| Simulator | [`native_sim/native/64`, `native_sim`](docs/boards/zephyr/native_sim.md) | [`sim`, `qemu-armv7a`](docs/boards/nuttx/simulator_and_qemu.md) |
| Pimoroni Pico Plus 2 W | [`pico_plus2/rp2350b/m33_0/w`](docs/boards/zephyr/pico_plus2.md) | [`pimoroni-pico-plus-2-w`](docs/boards/nuttx/pico_plus2_w.md) |
| Espressif ESP32-S3-DevKitC-1 | [`esp32s3_devkitc/esp32s3/procpu`](docs/boards/zephyr/esp32s3_devkitc.md) | [`esp32s3-devkit`](docs/boards/nuttx/esp32s3_devkitc.md) |
| ST B-U585I-IOT02A | [`b_u585i_iot02a`](docs/boards/zephyr/b_u585i_iot02a.md) | No |

## Documentation

The [documentation](docs/README.md) has everything else. Some good places to start:

- [Architecture](docs/Architecture.md): how it works
- [Writing containers](docs/WritingContainers.md): what a container can do, and its limits
- Ocre in your [Linux application](docs/EmbeddingOcre.md) or your [firmware](docs/CustomZephyrApplication.md)
- [How to contribute](.github/CONTRIBUTING.md)

## License

Distributed under the Apache License 2.0. See [LICENSE](https://github.com/project-ocre/ocre-runtime/blob/main/LICENSE) for more information.

---

## More Info

- **[Website](https://lfedge.org/projects/ocre/)**: For a high-level overview of the Ocre project, and its goals, visit our website.
- **[Docs](https://docs.project-ocre.org/)**: For more detailed information about the Ocre runtime, visit Ocre docs.
- **[Wiki](https://lf-edge.atlassian.net/wiki/spaces/OCRE/overview?homepageId=14909442)**: For a full project overview, FAQs, project roadmap, and governance information, visit the Ocre Wiki.
- **[Slack](https://lfedge.slack.com/archives/C07F190CC3X)**: If you need support or simply want to discuss all things Ocre, head on over to our Slack channel (`#ocre`) on LFEdge's Slack org.
- **[Mailing list](https://lists.lfedge.org/g/Ocre-TSC)**: Join the Ocre Technical Steering Committee (TSC) mailing list to stay up to date with important project announcements, discussions, and meetings.
