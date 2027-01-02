<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Using virtual files

A container can have files that are not in any filesystem. A *driver* of Ocre serves them, and decides what happens when they are read or written. The container uses them like any other file, with `open()`, `read()`, `write()` and `poll()`.

```sh
ocre run -D /dev/tick=timer,every=1000 -D /dev/server=tcp_client,dst=example.com,port=80 my-image
```

In this container, a read of `/dev/tick` waits for the next second, and `/dev/server` is a connection to a web server.

## Why files

- **Nothing to learn, and nothing to install.** Every programming language can use files. The container does not need a library or a special build.
- **You choose what is behind the path, not the image.** The program opens `/dev/led/value`. Which pin `/dev/led` is, is an option of `ocre run`. So the same image works everywhere.
- **Easy to test.** On your computer, put a usual file in the same path. If the image needs something else there, Ocre gives a [warning](../Images.md#if-the-driver-does-not-fit). For a pin, which is a directory, also [switch off what the image needs](protocols/pin.md#without-a-pin).
- **The container only gets what you give it.** With `tcp_client` it can talk to one server, but it does not have the network.

## The first example

This program waits for three lines, and counts them. Save it as `tick.c`:

<!-- file: tick.c -->

```c
#include <stdio.h>

int main(void)
{
	FILE *tick = fopen("/dev/tick", "r");
	char line[32];

	if (!tick) {
		perror("/dev/tick");
		return 1;
	}

	for (int i = 1; i <= 3 && fgets(line, sizeof(line), tick); i++) {
		printf("tick %d\n", i);
	}

	fclose(tick);

	return 0;
}
```

1. Compile it with the WASI SDK, which is in the [Devcontainers](../../building/Devcontainers.md):

   ```sh
   /opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o tick.wasm tick.c
   ```

2. Make an image of it, with [`ocre-image`](../../containers/BuildingImages.md#with-ocre-image):

   ```sh
   ocre-image build -t tick:1.0 -o tick.tar tick.wasm
   ```

3. Get `ocre`. On Linux, [install it](../Packages.md) or [build it](../../building/Linux.md#build-and-run).

   <!-- only: nuttx, zephyr -->

   Or use the simulator of NuttX or Zephyr, which also needs Linux. From the root of the repository, build the [firmware](../../building/samples/firmware.md) with the network of your computer, and start it. The commands of the next steps are then for its console. With NuttX:

   ```sh
   src/samples/firmware/nuttx/build.sh sim
   build/firmware/nuttx
   ```

   With Zephyr:

   ```sh
   west build -p always -b native_sim/native/64 src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
   west build -t run
   ```

   <!-- end -->

4. Give the image to Ocre:

   ```sh
   ocre load tick.tar
   ```

   <!-- only: nuttx, zephyr -->

   A simulator and a board do not have the files of your computer. So start a web server in the directory of `tick.tar`, in another terminal:

   ```sh
   python3 -m http.server 8000
   ```

   And load the image from it. For a board, use the address of your computer:

   ```sh
   ocre load http://127.0.0.1:8000/tick.tar
   ```

   <!-- end -->

5. Run it. The [driver `timer`](drivers/timer.md) writes a line to `/dev/tick` each second:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/tick=timer,every=1000 tick:1.0
```

It prints a line each second, and then it ends:

```
tick 1
tick 2
tick 3
```

Without the option `-D`, there is no such file:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm tick:1.0
```

```
/dev/tick: No such file or directory
```

The program does not know that there is a timer. On Linux, try it with a usual file. The [driver `bind`](drivers/bind.md) puts it in the same place:

<!-- run: linux -->

```sh
printf 'one\ntwo\n' > /tmp/lines.txt
ocre run --rm -D /dev/tick=bind,src=/tmp/lines.txt tick:1.0
```

```
tick 1
tick 2
```

## What an image needs

The image of this example does not say that it needs a timer. So whoever forgets the option only gets the error of the program. An image can [say what it needs](../../containers/BuildingImages.md#say-what-the-program-needs). Then Ocre checks it when the container is created, and tells the user what is missing.

For this, each driver has a *protocol*: what the program can do with the file. The image names the protocol, and you can choose every driver that has it. For example, the drivers `tcp_client`, `stream` and `pipe` all give a [`connection`](protocols/connection.md). [Protocols](protocols/README.md) has the list.

## The drivers

The drivers are in groups, by how the container uses the file:

**Files.** They work like a file or a device of the system, with `read()` and `write()`. In this group, `lseek()` only works for the regular files of `bind`.

| Driver | What the file is | Protocol | Status |
|--------|------------------|----------|--------|
| [`null`](drivers/null.md) | Always empty. It discards what is written | [`null`](protocols/null.md) | Stable |
| [`random`](drivers/random.md) | Random numbers, also for keys | [`random`](protocols/random.md) | Experimental |
| [`bind`](drivers/bind.md) | A file or a directory of the host, also read-only | [`file`](protocols/file.md), [`directory`](protocols/directory.md), [`device`](protocols/device.md) | Stable |

**Connections.** They work like a socket: a stream of bytes in both directions, with `read()`, `write()`, `poll()` and `shutdown()`. A server gets a new file for each client, with `accept()`.

| Driver | What the file is | Protocol | Status |
|--------|------------------|----------|--------|
| [`pipe`](drivers/pipe.md) | A connection between exactly two containers | [`connection`](protocols/connection.md), or [`packets`](protocols/packets.md) with `packet` | Stable |
| [`stream`](drivers/stream.md) | A connection to a server in another container | [`connection`](protocols/connection.md), or [`packets`](protocols/packets.md) with `packet` | Stable |
| [`stream`](drivers/stream.md) with `server` | The server for it | [`server`](protocols/server.md), or [`packet-server`](protocols/packet-server.md) with `packet` | Stable |
| [`tcp_client`](drivers/tcp_client.md) | A connection to one server | [`connection`](protocols/connection.md) | Stable |
| [`tcp_server`](drivers/tcp_server.md) | A server on one port | [`server`](protocols/server.md) | Stable |
| [`net`](drivers/net.md) | A directory with the whole network: TCP, UDP and names | [`network`](protocols/network.md) | Experimental |

**Timers and messages.** Each `read()` returns one record, and each `write()` is one command or one message. The format is on the page of the driver.

| Driver | What the file is | Protocol | Status |
|--------|------------------|----------|--------|
| [`timer`](drivers/timer.md) | A read waits until the timer expires. Text | [`timer`](protocols/timer.md) | Experimental |
| [`timerfd`](drivers/timerfd.md) | A `timerfd` of Linux, for programs that use it. Binary | [`timerfd`](protocols/timerfd.md) | Experimental |
| [`messages`](drivers/messages.md) | A topic: messages from one container to others | [`topic`](protocols/topic.md), [`topics`](protocols/topics.md) | Experimental |

**Hardware.** Each pin and each register belongs to only one container.

| Driver | What the file is | Protocol | Status |
|--------|------------------|----------|--------|
| [`gpio`](drivers/gpio.md) | A directory for a pin of the board, with its level and its changes. Text | [`pin`](protocols/pin.md) | Experimental |
| [`mmio`](drivers/mmio.md) | The registers of a device, at their offsets | [`registers`](protocols/registers.md) | Experimental |

If there is no driver for what you need, [write one](../../building/application/WritingDrivers.md).

<!-- only: nuttx, zephyr -->

### Differences between the systems

An image with virtual files runs on Linux, NuttX and Zephyr without a change, and usually with the same option `-D`. These are the exceptions, and the page of each driver has the details:

| Driver | Linux | NuttX | Zephyr | What can change |
|---|---|---|---|---|
| [`null`](drivers/null.md#null) | Yes | Yes | Yes | Nothing |
| [`random`](drivers/random.md#differences-between-the-systems) | Yes | Yes, but only with `nowait` if there is no good generator | The same | `-D`, for a system without a generator |
| [`bind`](drivers/bind.md#differences-between-the-systems) | Yes | Yes | Yes, but no devices | The path in `-D`. A program that uses a device, or that does not call `fsync()` |
| [`pipe`](drivers/pipe.md#differences-between-the-systems) | Yes | Yes, 1 KB can wait | The same | A program that writes much before it reads |
| [`stream`](drivers/stream.md#differences-between-the-systems) | Yes | Yes, 1 KB can wait, 15 clients | The same | The same, or a server with more clients |
| [`tcp_client`](drivers/tcp_client.md#differences-between-the-systems) | Yes | Yes, 5 sockets | Yes, 5 sockets, no `shutdown()` | A program that ends its request with `shutdown()` |
| [`tcp_server`](drivers/tcp_server.md#differences-between-the-systems) | Yes | Yes, 4 clients, only IPv4 | Yes, 4 clients, no `shutdown()` | A server with more clients |
| [`net`](drivers/net.md#differences-between-the-systems) | Yes | Yes, with the limits of `tcp_client` and `tcp_server` on NuttX. UDP if it is enabled | Yes, with the limits of `tcp_client` and `tcp_server` on Zephyr. UDP if it is enabled | The same, or a program that uses UDP |
| [`timer`](drivers/timer.md#differences-between-the-systems) | Yes | Yes, precise to a tick | The same | Nothing, except for very short times |
| [`timerfd`](drivers/timerfd.md#differences-between-the-systems) | Yes | Yes, precise to a tick | The same | Nothing, except for very short times |
| [`messages`](drivers/messages.md#differences-between-the-systems) | Yes | Yes | Yes | Nothing |
| [`gpio`](drivers/gpio.md#differences-between-the-systems) | Yes | Yes, with `name`, or `port` and `pin` | Yes, with `name`, or `port` and `pin` | `-D`, except with a `name` that all of them have |
| [`mmio`](drivers/mmio.md#differences-between-the-systems) | Yes | Yes, if it is enabled | Yes, if it is enabled | `-D` and the program, for each processor |

**An image that was only tested on Linux can wait forever on NuttX and Zephyr,** if both sides of a `pipe` or `stream` write more than 1 KB before they read. On Linux, much more can wait, so there it works.

The numbers are the ones of the default options, and each container can have [fewer open files](Mounting.md#what-the-container-can-do) on NuttX and Zephyr. To find these problems, also test the image in a simulator, for [NuttX](../../building/boards/nuttx/simulator.md) or [Zephyr](../../building/boards/zephyr/simulator.md).

<!-- end -->

On Linux, the drivers are always there, and each one has a manual page, such as `man ocre-vfs-timer`.<!-- only: nuttx, zephyr --> On [NuttX and Zephyr](#nuttx-and-zephyr), each one has an option of the build.<!-- end -->

### Stable and experimental

Virtual files are new in this version of Ocre.

- **Stable:** the file works like something that every program already knows: a file, a pipe or a socket. A later version of Ocre does not change what the container reads and writes there.
- **Experimental:** what the container reads and writes is a format of Ocre, such as the commands of a timer, or the names of the files in a directory, or the driver is new. It can change in a later version, and then the images that use it have to change too. The [changelog](../../../CHANGELOG.md) lists such changes.

The interface for [your own drivers](../../building/application/WritingDrivers.md), `<ocre/vfs.h>`, is experimental too.

The options `-v` and `-k` do not change, also where they are a short form of a driver. With `-k networking`, the functions for sockets stay as they are. Only the names of the files in its directory `/net` are experimental, as for the driver [`net`](drivers/net.md).

## Virtual file, mount or capability

| The container needs | Use |
|---------------------|-----|
| A timer, or to wait for a timer and something else together | The driver [`timer`](drivers/timer.md) |
| `timerfd_create()`, because it was written for Linux | The driver [`timerfd`](drivers/timerfd.md) |
| Random numbers for keys, or `/dev/random` | The driver [`random`](drivers/random.md) |
| To talk to one server | The driver [`tcp_client`](drivers/tcp_client.md) |
| To accept connections on one port | The driver [`tcp_server`](drivers/tcp_server.md) |
| Servers or ports that it only knows later | The driver [`net`](drivers/net.md), or its short form, the capability `networking` |
| UDP | The driver [`net`](drivers/net.md) with the option `udp` |
| The address of a client, or the addresses of a name | The driver [`net`](drivers/net.md#sockets-the-own-and-the-other-address) |
| Its own files | The capability [`filesystem`](../../containers/WritingContainers.md#files) |
| Directories or files of the host, also shared with others or read-only | A mount, [`-v`](../../containers/WritingContainers.md#files), which is a short form of the driver [`bind`](drivers/bind.md) |
| A serial port or another device of Linux<!-- only: nuttx -->, or a [device of NuttX](drivers/bind.md#a-pin-of-nuttx)<!-- end --> | A mount, or the driver [`bind`](drivers/bind.md#devices) |
| To send values or events to other containers, or to get them | The driver [`messages`](drivers/messages.md) |
| To ask another container, or to send data to it that must arrive complete | The driver [`pipe`](drivers/pipe.md) for two containers, and [`stream`](drivers/stream.md) for a server with several clients |
| A pin | The driver [`gpio`](drivers/gpio.md) |
| A device without a driver | The driver [`mmio`](drivers/mmio.md), if you trust whoever creates the containers |

They can be used together. A container can also have virtual files without any capability.

<!-- only: nuttx, zephyr -->

## NuttX and Zephyr

Each driver has an option, and there is one for all of them, `CONFIG_OCRE_VFS`. They have the same names on both systems. Without it, a container with virtual files is not created. Only [directories](drivers/bind.md#only-directories) that can be written also work without it. The [firmware](../../building/samples/firmware.md) samples enable all of them.

| Option | Default |
|--------|---------|
| `CONFIG_OCRE_VFS` | No |
| `CONFIG_OCRE_VFS_NULL` | Yes |
| `CONFIG_OCRE_VFS_RANDOM` | Yes. Check where the [random numbers](drivers/random.md#differences-between-the-systems) come from |
| `CONFIG_OCRE_VFS_TIMER`, `CONFIG_OCRE_VFS_TIMERFD` | Yes |
| `CONFIG_OCRE_VFS_BIND` | With `CONFIG_OCRE_FILESYSTEM` |
| `CONFIG_OCRE_VFS_TCP_CLIENT`, `CONFIG_OCRE_VFS_TCP_SERVER`, `CONFIG_OCRE_VFS_NET` | With `CONFIG_NET_TCP`. NuttX also needs `CONFIG_NET_IPv4` |
| `CONFIG_OCRE_VFS_NET_SOCKETS`, `CONFIG_OCRE_VFS_TCP_QUEUE` | 5 connections and servers for each option `-D`, and 2 clients that wait for each server. Check the [limits](drivers/tcp_server.md#differences-between-the-systems) |
| `CONFIG_OCRE_VFS_NET_UDP` | No. Check [why](drivers/net.md#udp-on-nuttx-and-zephyr) |
| `CONFIG_OCRE_VFS_NET_LOOKUPS` | 2 names that each option `-D` for `net` can look up at the same time |
| `CONFIG_OCRE_VFS_MESSAGES` | Yes |
| `CONFIG_OCRE_VFS_MESSAGES_SIZE`, `CONFIG_OCRE_VFS_MESSAGES_QUEUE` | 1024 bytes for a message, and 16 messages for each reader. Check the [limits](drivers/messages.md#differences-between-the-systems) |
| `CONFIG_OCRE_VFS_STREAM`, `CONFIG_OCRE_VFS_PIPE` | Yes |
| `CONFIG_OCRE_VFS_STREAM_SIZE`, `CONFIG_OCRE_VFS_STREAM_QUEUE` | 1024 bytes for each direction of a connection, and 4 clients that wait for each server. Check the [limits](drivers/stream.md#differences-between-the-systems) |
| `CONFIG_OCRE_VFS_GPIO` | With `CONFIG_DEV_GPIO` on NuttX, and with `CONFIG_GPIO` on Zephyr |
| `CONFIG_OCRE_VFS_MMIO` | No. Check its [risks](drivers/mmio.md#security) first |
| `CONFIG_OCRE_VFS_MMIO_START`, `CONFIG_OCRE_VFS_MMIO_END` | `0x0` and `0xffffffff`: all addresses are [allowed](drivers/mmio.md#security) |
| `CONFIG_OCRE_VFS_MAX_FILES` | 16 virtual files open at the same time, for each container |

### NuttX

`CONFIG_OCRE_VFS` enables `CONFIG_EVENT_FD`, because each container with virtual files needs one event. If more than two threads of a container wait at the same time, increase `CONFIG_EVENT_FD_NPOLLWAITERS`. Check the other [limits](../../building/application/NuttxConfiguration.md#limits) too.

`CONFIG_OCRE_VFS_MMIO` depends on `CONFIG_BUILD_FLAT`. A NuttX with only IPv6 does not have the three drivers for the network.

### Zephyr

The [limits](../../building/application/ZephyrConfiguration.md#limits) say what else each container with virtual files needs.

<!-- end -->

## More

- [Mounting](Mounting.md): paths, options, quotes, errors and security
- [Protocols](protocols/README.md): what a program can rely on, whatever driver the user chooses
- [From `ocre:api` to virtual files](../../containers/FromOcreApi.md), for containers that were written for older versions
- [Virtual files in the library](../../building/application/VirtualFiles.md), for your own application
- [Writing a VFS driver](../../building/application/WritingDrivers.md), also for your own application
- [Virtual files (VFS)](../../how-it-works/VirtualFiles.md): how they work inside, for anyone who changes Ocre
