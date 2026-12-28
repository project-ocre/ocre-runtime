<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# server

A server that accepts connections from other programs. This page is for anyone who writes a container that is a server, or a driver that serves this protocol. It says what works with every driver.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.web="/dev/web=server,about=The page with the state of the device"
```

## Words

| Word | The program |
|---|---|
| None | Accepts connections |
| `half-close` | Has clients that end their request with `shutdown()`, or does this itself, and the answer still has to arrive |

## Which drivers fit

| Driver | `server` | `half-close` |
|---|---|---|
| [`tcp_server`](../drivers/tcp_server.md): the clients are in the network | Yes | On Linux and NuttX. Zephyr cannot do it |
| [`stream`](../drivers/stream.md) with `server`, without `packet`: the clients are other containers | Yes | Yes |

## What the program can rely on

| Function | What it does |
|---|---|
| `open()` | Starts the server. From now on, clients can connect. It fails with `EADDRINUSE` if somebody else is this server |
| `accept()` | Waits for the next client, and returns a new file, which is a [`connection`](connection.md#what-the-program-can-rely-on) |
| `accept()` with `O_NONBLOCK` | Fails with `EAGAIN` if no client waits |
| `poll()` | Can be read if a client waits for `accept()` |
| `close()` | Ends the server. The connections that were accepted continue |

| Error | Reason |
|---|---|
| `EMFILE` for `accept()` | There are too many files or connections. The client is not lost: close a connection, and try again |
| `ENOTCONN` for `read()` and `write()` | The file is the server. Use the one that `accept()` returns |

- `accept()` does not tell who the client is.
- The program can have at least 4 clients at the same time, with the default options of the firmware. On Linux, many more are possible.
- A client can connect and then do nothing. So use `poll()` for the server and for all the clients, and do not wait for only one of them.

[`tcp_server`](../drivers/tcp_server.md#example) and [`stream`](../drivers/stream.md#example) have examples.
