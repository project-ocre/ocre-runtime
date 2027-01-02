<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Samples

Ocre has two kinds of samples, and each one has a page with its commands and with what you see:

- [Container samples](#container-samples) are programs that run in a container. Their images are in a registry, so you can run them without a build.
- [Firmware samples](#firmware-samples) are programs that have Ocre inside, and run containers. They show how to use Ocre on a device, or in your own application.

If Ocre is new for you, begin with [hello-world](hello-world.md), and then [blink](blink.md).

## Container samples

They are in C, and a part of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk). The page of each one explains how to run it, how it works, and how to change it. The command that creates the container says which pin, network or directory it gets, so the same image works on every system and on every board.

The ones with a network need a way to them. In the [Quick start](../../using/QuickStart.md), Ocre runs in Docker, so there you have to start the container of Docker with a port, such as `-p 8000:8000`. The page of each sample says more.

The name of an image is `ghcr.io/project-ocre/samples/NAME:edge`, with the `NAME` of the last column. `edge` is the newest version:

| Sample | What it shows | What it needs | Where it runs | Images |
|--------|---------------|---------------|---------------|--------|
| [hello-world](hello-world.md) | The smallest program, and how to build an image with Docker or Podman | Nothing | Linux, NuttX, Zephyr | `hello-world` |
| [blink](blink.md) | A LED and a timer | A LED. On Linux, a file is enough | Linux, NuttX, Zephyr | `blink` |
| [button](button.md) | How to wait for a button | A button | Linux with pins, such as a Raspberry Pi. NuttX, also in the simulator. Zephyr, but not in the simulator or in QEMU | `button` |
| [temperature-sensor](temperature-sensor.md) | How to send values to other containers | A topic for messages. The sensor is not real | Linux, NuttX, Zephyr | `temperature-sensor` |
| [temperature-display](temperature-display.md) | How to wait for the values of another container, but not forever | A topic for messages | Linux, NuttX, Zephyr | `temperature-display` |
| [messaging](messaging.md) | Several containers send messages, and one gets all of them | Topics for messages | Linux, NuttX, Zephyr | `publisher`, `subscriber` |
| [filesystem](filesystem.md) | Files and directories, and how long they stay | The capability `filesystem` | Linux, NuttX, Zephyr | `filesystem` |
| [filesystem-full](filesystem-full.md) | Most of the functions of the C library for files, with only 64 KB of memory | The capability `filesystem` | Linux, NuttX, Zephyr | `filesystem-full` |
| [shared-filesystem](shared-filesystem.md) | Two containers that share files | A volume or a directory | Linux, NuttX, Zephyr | `shared-filesystem-writer`, `shared-filesystem-reader` |
| [echo-server](echo-server.md) | A TCP server with the usual functions for sockets | A network | Linux, NuttX, Zephyr | `echo-server` |
| [webserver](webserver.md) | A small web server | A network | Linux, NuttX, Zephyr | `webserver` |
| [webserver-complex](webserver-complex.md) | A web server with several pages, a WebSocket and an API | A network | Linux, NuttX, Zephyr | `webserver-complex` |
| [modbus-server](modbus-server.md) | A device for the protocol Modbus TCP | A network | Linux, NuttX, Zephyr | `modbus-server` |
| [log_mirror_forwarder](log_mirror_forwarder.md) | A log in a web page, files in the image, and MQTT | A network, and a directory with a log. More memory than the others | Linux, NuttX, Zephyr | `log_mirror_forwarder` |

`webserver`, `webserver-complex` and `log_mirror_forwarder` contain the library Mongoose, and have the license GPL-2.0-only. Their pages explain what this means for you.

The Ocre SDK also has [programs for the tests](https://github.com/project-ocre/ocre-sdk/blob/main/testing/README.md) of Ocre. They are not examples.

## Firmware samples

They are in the directory `src/samples` of the `ocre-runtime` repository. `firmware` is ready to use. The others are small programs that show how to use the [Ocre Library](../../building/application/OcreLibrary.md). You build them yourself, but each release also has the [firmware](../../building/samples/firmware.md#the-firmware-of-a-release), ready to flash.

| Sample | What it shows | What it needs | Where it runs |
|--------|---------------|---------------|---------------|
| [firmware](../../building/samples/firmware.md) | The shell with the `ocre` command, as a complete firmware | A board, or the simulator or QEMU | NuttX, Zephyr |
| [mini](../../building/samples/mini.md) | The smallest program that uses the library. It runs a single container | Nothing. Also works on a board | Linux, NuttX, Zephyr |
| [demo](../../building/samples/demo.md) | A few containers, one after the other, with capabilities and volumes | Nothing. Also works on a board | Linux, NuttX, Zephyr |
| [custom-runtime](../../building/samples/custom-runtime.md) | Containers that are not WebAssembly, with a runtime engine of its own | Nothing | Linux |
