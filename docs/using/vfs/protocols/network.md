<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# network

A directory with the whole network. The program chooses the servers that it talks to, and the ports where it listens. This page is for anyone who writes a container that needs this, or a driver that serves it.

**Experimental:** the names in this directory can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.network="/net=network,connect"
```

**Only use it if the program really has to choose.** For one server, use [`connection`](connection.md), and for one port, [`server`](server.md). Then the user can allow only this.

## Words

| Word | The program uses |
|---|---|
| `connect` | `tcp/` and `dns/` |
| `listen` | `tcp-listen/` |
| `udp` | `udp/`, `udp-listen/` and `dns/` |

They can be used together, as in `/net=network,connect,udp`. Always write the ones that the program needs. Without a word, every `net` fits, also one that does not allow what the program does.

## Which driver fits

The driver is [`net`](../drivers/net.md), and its options are the same words:

| Option `-D` | Serves |
|---|---|
| `/net=net` | `network,connect,listen,udp`. In a firmware without UDP, `network,connect,listen` |
| `/net=net,connect` | `network,connect` |
| `/net=net,listen`, `/net=net,listen=8080` | `network,listen` |
| `/net=net,connect,udp` | `network,connect,udp`, and so on |

The capability `networking` is a short form of `-D /net=net`. **So use the path `/net` in your program.** Then the user can also write `-k networking`.

## What the program can rely on

| Path | What it is |
|---|---|
| `tcp/HOST:PORT` | `open()` connects to this server. The file is a [`connection`](connection.md#what-the-program-can-rely-on) |
| `tcp-listen/PORT`, `tcp-listen/ADDRESS:PORT` | `open()` starts a server. The file is a [`server`](server.md#what-the-program-can-rely-on) |
| `udp/HOST:PORT` | Datagrams to this address, and its answers. One write is one datagram, and one read too |
| `udp-listen/PORT`, `udp-listen/ADDRESS:PORT` | Datagrams from everybody, and to everybody. The first line of each one is the address, such as `192.168.1.7:47300` |
| `dns/NAME` | A text with the addresses of this name, one in each line |
| `sockets/N` | A text about an open file of this directory: its state, its own address and the one of the other side. `N` is `st_ino` of `fstat()` |

- An IPv6 address has brackets: `tcp/[::1]:80`. Every address that the program reads can be a part of a path.
- What the user does not allow fails with `EACCES`.
- `half-close` is not a word here. On Zephyr, the connections of `tcp/` do not have it.

The page of the driver [`net`](../drivers/net.md) has the details, the errors and examples.
