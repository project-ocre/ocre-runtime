<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Protocols

This page is for anyone who writes a container, makes an image, or writes a driver. It explains what a protocol is, and has the list of them.

A *protocol* says what a program can do with a virtual file: which functions work, what a read returns, and what an error means. It has a name, such as `connection`. An image uses this name to say [what it needs](../../../containers/ImageFormat.md#needs):

```dockerfile
LABEL org.project-ocre.need.server="/dev/server=connection"
```

The image does not name a driver. So the user can choose any driver that serves the protocol: a server in the network, or another container of the same device. The program does not notice the difference:

<!-- not run: it only shows the options -->

```sh
ocre run -D /dev/server=tcp_client,dst=192.168.1.7,port=5000 my-image
ocre run -D /dev/server=stream,name=server my-image
```

A program can use the same protocol for several files. Then the image has one label for each file, with another name and another path:

```dockerfile
LABEL org.project-ocre.need.upstream="/dev/upstream=connection"
LABEL org.project-ocre.need.log="/dev/log=connection"
```

The user gives a driver for [each of them](../../Images.md#several-files-with-the-same-protocol).

If the driver serves another protocol, the container is [not created](../../Images.md#what-an-image-needs). Only the drivers `bind` and `null` can give a [warning](../../Images.md#if-the-driver-does-not-fit) instead, because everything can be behind them.

## The protocols

Some protocols have words, which say more about what the program needs. In an image, they come after the name, as in `/dev/led=pin,out`.

| Protocol | Words | What the file is | Drivers | Status |
|---|---|---|---|---|
| [`connection`](connection.md) | `ro`, `wo`, `half-close` | A stream of bytes in both directions | [`tcp_client`](../drivers/tcp_client.md), [`stream`](../drivers/stream.md), [`pipe`](../drivers/pipe.md) | Stable |
| [`server`](server.md) | `half-close` | A server. `accept()` gives a `connection` | [`tcp_server`](../drivers/tcp_server.md), [`stream`](../drivers/stream.md) with `server` | Stable |
| [`packets`](packets.md) | | A connection where each read is one packet | [`stream`](../drivers/stream.md) and [`pipe`](../drivers/pipe.md) with `packet` | Stable |
| [`packet-server`](packet-server.md) | | A server. `accept()` gives `packets` | [`stream`](../drivers/stream.md) with `server` and `packet` | Stable |
| [`network`](network.md) | `connect`, `listen`, `udp` | A directory with the whole network | [`net`](../drivers/net.md) | Experimental |
| [`topic`](topic.md) | `ro`, `wo`, `lost` | Messages of one topic. Each read is one message | [`messages`](../drivers/messages.md) with `topic` | Experimental |
| [`topics`](topics.md) | `ro`, `wo`, `lost` | A directory with a `topic` for each name | [`messages`](../drivers/messages.md) | Experimental |
| [`timer`](timer.md) | | A read waits until a time is over. Text | [`timer`](../drivers/timer.md) | Experimental |
| [`timerfd`](timerfd.md) | | The same, in the binary format of Linux | [`timerfd`](../drivers/timerfd.md) | Experimental |
| [`pin`](pin.md) | `in`, `out`, `edge` | A directory for a pin of the board | [`gpio`](../drivers/gpio.md) | Experimental |
| [`registers`](registers.md) | `width=N`, `ro` | The registers of a device | [`mmio`](../drivers/mmio.md) | Experimental |
| [`random`](random.md) | | Random bytes | [`random`](../drivers/random.md) | Experimental |
| [`null`](null.md) | | Always empty. It discards what is written | [`null`](../drivers/null.md) | Stable |
| [`file`](file.md) | `ro` | A file of the host | [`bind`](../drivers/bind.md), `-v` | Stable |
| [`directory`](directory.md) | `ro` | A directory of the host, or a volume | [`bind`](../drivers/bind.md), `-v` | Stable |
| [`device`](device.md) | `ro` | A character device of the host, such as a serial port | [`bind`](../drivers/bind.md), `-v` | Stable |

[When a protocol fits](../../../containers/ImageFormat.md#when-a-protocol-fits) has the rules for the words. [Automatic mounts](../../../containers/ImageFormat.md#automatic-mounts) says for which protocols the user does not have to give anything.

## Names are a promise

- A name without a dot belongs to Ocre.
- A driver of an application can serve one of these protocols, or have its own. The name of your own protocol begins with a domain in reverse order: `com.example.camera`.
- **Stable:** what the program can rely on does not change. A change that breaks a program gets a new name with a number, such as `connection/2`. A driver can serve both, so old images still work.
- **Experimental:** it can still change in a later version of Ocre, without a new name. `ocre image inspect` and `ocre-image build` say it if an image needs such a protocol. This is the same as [for the drivers](../README.md#stable-and-experimental).

A new protocol needs a page here, and a test that runs with every driver that serves it.

## For anyone who writes a driver

The page of a protocol is its specification. A driver that serves the protocol has to do everything that is there. It can do more, but then a program that uses this only works with your driver. [Say which protocol it serves](../../../building/application/WritingDrivers.md#say-which-protocol-it-serves) explains how to do it.

What is the same for all the virtual files, such as `open()` with `O_CREAT`, is in [Mounting](../Mounting.md#what-the-container-can-do). A driver gets it from Ocre.
