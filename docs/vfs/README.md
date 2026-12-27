<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Virtual files

A container can have files that are not in any filesystem. A *driver* of Ocre serves them, and decides what happens when they are read or written. The container uses them like any other file, with `open()`, `read()`, `write()` and `poll()`.

```sh
ocre run -D /dev/tick=timer,every=1000 -D /dev/server=tcp_client,dst=example.com,port=80 my-image.wasm
```

In this container, a read of `/dev/tick` waits for the next second, and `/dev/server` is a connection to a web server.

## Why files

- **Nothing to learn, and nothing to install.** Every programming language can use files. The container does not need a library or a special build.
- **You choose what is behind the path, not the image.** The program opens `/dev/led/value`. Which pin `/dev/led` is, is an option of `ocre run`. So the same image works on all the boards.
- **Easy to test.** On your computer, put a usual file in the same path.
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

1. Compile it with the WASI SDK, which is in the [Devcontainers](../Devcontainers.md):

   ```sh
   /opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o tick.wasm tick.c
   ```

2. Get `ocre`. On Linux, [install it](../Packages.md) or [build it](../GetStartedLinux.md#main-ocre-library-and-samples).

   Or use the Zephyr simulator, which also needs Linux. From the root of the repository, build the [firmware](../samples/firmware.md) with the network of your computer, and start it. The commands of the next steps are then for its console:

   ```sh
   west build -p always -b native_sim/native/64 src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
   west build -t run
   ```

3. Give the image to Ocre. In another terminal, start a web server in the directory of `tick.wasm`:

   ```sh
   python3 -m http.server 8000
   ```

   And download the image from it:

   ```sh
   ocre pull http://127.0.0.1:8000/tick.wasm
   ```

4. Run it. The [driver `timer`](drivers/timer.md) writes a line to `/dev/tick` each second:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/tick=timer,every=1000 tick.wasm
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
ocre run --rm tick.wasm
```

```
/dev/tick: No such file or directory
```

The program does not know that there is a timer. On Linux, try it with a usual file. The [driver `bind`](drivers/bind.md) puts it in the same place:

<!-- run: linux -->

```sh
printf 'one\ntwo\n' > /tmp/lines.txt
ocre run --rm -D /dev/tick=bind,src=/tmp/lines.txt tick.wasm
```

```
tick 1
tick 2
```

## The drivers

The drivers are in groups, by how the container uses the file:

**Files.** They work like a file of a disk, with `read()`, `write()` and `lseek()`.

| Driver | What the file is | Works on | Status |
|--------|------------------|----------|--------|
| [`null`](drivers/null.md) | Always empty. It discards what is written | Linux, Zephyr, NuttX | Stable |
| [`bind`](drivers/bind.md) | A file or a directory of the host, also read-only | Linux, Zephyr, NuttX | Stable |

**Connections.** They work like a socket: a stream of bytes in both directions, with `read()`, `write()`, `poll()` and `shutdown()`. A server gets a new file for each client, with `accept()`.

| Driver | What the file is | Works on | Status |
|--------|------------------|----------|--------|
| [`pipe`](drivers/pipe.md) | A connection between exactly two containers | Linux, Zephyr, NuttX | Stable |
| [`stream`](drivers/stream.md) | A connection to a server in another container | Linux, Zephyr, NuttX | Stable |
| [`tcp_client`](drivers/tcp_client.md) | A connection to one server, or to any of them | Linux, Zephyr, NuttX | Stable, except the directory |
| [`tcp_server`](drivers/tcp_server.md) | A server on one port | Linux, Zephyr, NuttX | Stable |
| [`net`](drivers/net.md) | A directory with all the servers and ports | Linux, Zephyr, NuttX | Experimental |

**Timers and messages.** Each `read()` returns one record, and each `write()` is one command or one message. The format is on the page of the driver.

| Driver | What the file is | Works on | Status |
|--------|------------------|----------|--------|
| [`timer`](drivers/timer.md) | A read waits until the timer expires. Text | Linux, Zephyr, NuttX | Experimental |
| [`timerfd`](drivers/timerfd.md) | A `timerfd` of Linux, for programs that use it. Binary | Linux, Zephyr, NuttX | Experimental |
| [`messages`](drivers/messages.md) | A topic: messages from one container to others | Linux, Zephyr, NuttX | Experimental |

**Hardware.** Only in a firmware.

| Driver | What the file is | Works on | Status |
|--------|------------------|----------|--------|
| [`gpio`](drivers/gpio.md) | A directory with the level of a pin of the board, and its changes. Text | Zephyr, NuttX | Experimental |
| [`mmio`](drivers/mmio.md) | The registers of a device, at their offsets | Zephyr, NuttX | Experimental |

On Linux, the drivers are always there, and each one has a manual page, such as `man ocre-vfs-timer`. On [Zephyr](#zephyr) and [NuttX](#nuttx), each one has an option.

If there is no driver for what you need, [write one](WritingDrivers.md).

### Stable and experimental

Virtual files are new in this version of Ocre.

- **Stable:** the file works like something that every program already knows: a file, a pipe or a socket. A later version of Ocre does not change what the container reads and writes there.
- **Experimental:** what the container reads and writes is a format of Ocre, such as the commands of a timer, or the names of the files in a directory. It can still change in a later version, until it is declared stable. Then the images that use it have to change too. The [changelog](../../CHANGELOG.md) will say it.

The interface for [your own drivers](WritingDrivers.md), `<ocre/vfs.h>`, is experimental too.

The options `-v` and `-k` do not change, also where they are a short form of a driver. With `-k networking`, the functions for sockets stay as they are. Only the names of the files in its directory `/net` are experimental, as for the driver [`net`](drivers/net.md).

## Virtual file, mount or capability

| The container needs | Use |
|---------------------|-----|
| A timer, or to wait for a timer and something else together | The driver [`timer`](drivers/timer.md) |
| `timerfd_create()`, because it was written for Linux | The driver [`timerfd`](drivers/timerfd.md) |
| To talk to one server | The driver [`tcp_client`](drivers/tcp_client.md) |
| To accept connections on one port | The driver [`tcp_server`](drivers/tcp_server.md) |
| Servers or ports that it only knows later | The driver [`net`](drivers/net.md), or its short form, the capability `networking` |
| UDP | The capability [`networking`](../WritingContainers.md#network) |
| Its own files | The capability [`filesystem`](../WritingContainers.md#files) |
| Directories or files of the host, also shared with others or read-only | A mount, [`-v`](../WritingContainers.md#files), which is a short form of the driver [`bind`](drivers/bind.md) |
| A serial port or another device of Linux | A mount, or the driver [`bind`](drivers/bind.md#devices-of-linux) |
| To send values or events to other containers, or to get them | The driver [`messages`](drivers/messages.md) |
| To ask another container, or to send data to it that must arrive complete | The driver [`pipe`](drivers/pipe.md) for two containers, and [`stream`](drivers/stream.md) for a server with several clients |
| A pin | The driver [`gpio`](drivers/gpio.md) |
| A device without a driver | The driver [`mmio`](drivers/mmio.md), if you trust who creates the containers |

They can be used together. A container can also have virtual files without any capability.

## Zephyr

Virtual files need `CONFIG_OCRE_VFS`. The [firmware](../samples/firmware.md) sample enables it. Without it, a container with virtual files is not created. Only [directories](drivers/bind.md#only-directories) that can be written also work without it.

| Option                       | Default                                           |
|------------------------------|---------------------------------------------------|
| `CONFIG_OCRE_VFS`            | No                                                |
| `CONFIG_OCRE_VFS_NULL`       | Yes                                               |
| `CONFIG_OCRE_VFS_TIMER`, `CONFIG_OCRE_VFS_TIMERFD` | Yes                         |
| `CONFIG_OCRE_VFS_BIND`       | With `CONFIG_OCRE_FILESYSTEM`                     |
| `CONFIG_OCRE_VFS_TCP_CLIENT`, `CONFIG_OCRE_VFS_TCP_SERVER`, `CONFIG_OCRE_VFS_NET` | With `CONFIG_NET_TCP` |
| `CONFIG_OCRE_VFS_TCP_SOCKETS`, `CONFIG_OCRE_VFS_TCP_QUEUE` | 5 connections and servers for each option `-D`, and 2 clients that wait for each server. Check the [limits](drivers/tcp_server.md#limits) |
| `CONFIG_OCRE_VFS_MESSAGES`   | Yes                                               |
| `CONFIG_OCRE_VFS_MESSAGES_SIZE`, `CONFIG_OCRE_VFS_MESSAGES_QUEUE` | 1024 bytes for a message, and 16 messages for each reader. Check the [limits](drivers/messages.md#limits) |
| `CONFIG_OCRE_VFS_STREAM`, `CONFIG_OCRE_VFS_PIPE` | Yes                           |
| `CONFIG_OCRE_VFS_STREAM_SIZE`, `CONFIG_OCRE_VFS_STREAM_QUEUE` | 1024 bytes for each direction of a connection, and 4 clients that wait for each server. Check the [limits](drivers/stream.md#limits) |
| `CONFIG_OCRE_VFS_GPIO`       | With `CONFIG_GPIO`                                |
| `CONFIG_OCRE_VFS_MMIO`       | No. Check its [risks](drivers/mmio.md#security) first     |
| `CONFIG_OCRE_VFS_MAX_FILES`  | 16 virtual files open at the same time, for each container |

The [limits](../ZephyrConfiguration.md#limits) say what else each container with virtual files needs.

## NuttX

The options have the same names, but `CONFIG_OCRE_VFS` is enabled by default. `CONFIG_OCRE_VFS_GPIO` depends on `CONFIG_DEV_GPIO`, and `CONFIG_OCRE_VFS_MMIO` on `CONFIG_BUILD_FLAT`. It enables `CONFIG_EVENT_FD`, because each container with virtual files needs one event. If more than two threads of a container wait at the same time, increase `CONFIG_EVENT_FD_NPOLLWAITERS`.

## More

- [Mounting](Mounting.md): paths, options, quotes, errors and security
- [From `ocre:api` to virtual files](FromOcreApi.md), for containers that were written for older versions
- [Virtual files in the Ocre Library](Library.md)
- [Writing a driver](WritingDrivers.md)
- [How virtual files work](Internals.md), for who changes Ocre
