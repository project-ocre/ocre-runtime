<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Driver tcp_client

A file that is a connection to a server. The container can talk to this server, and to nothing else. It does not need the capability `networking`, the library for sockets, or the address of the server.

Without `dst` and `port`, it is a directory, and [the container chooses the servers](#the-container-chooses-the-server). Then it can reach everything that the device can reach.

It works on Linux, Zephyr and NuttX, with some differences on [Zephyr](#zephyr) and [NuttX](#nuttx). On the last two, it needs `CONFIG_OCRE_VFS_TCP_CLIENT`, which is enabled by default if there are virtual files and TCP.

**Stable** with `dst` and `port`: what the container reads and writes there does not change in a later version of Ocre. The [directory](#the-container-chooses-the-server) is experimental. Check [stable and experimental](../README.md#stable-and-experimental).

## Options

```
-D PATH=tcp_client,dst=HOST,port=PORT[,interface=NAME]
-D PATH=tcp_client[,interface=NAME]
```

| Option      | What it is                                     |
|-------------|------------------------------------------------|
| `dst=HOST`  | The server: a name, or an address              |
| `port=PORT` | The port, from 1 to 65535. It needs `dst`, and `dst` needs it |
| `interface=NAME` | Only connect through this [network interface](tcp_server.md#one-network-interface). It does not work on NuttX. The name of the server is looked up by the system, which can use another interface for this |

Ocre does not look for the server when the container is created. It does this each time that the file is opened. If a name has several addresses, it tries one after the other.

### The container chooses the server

With `-D /tcp=tcp_client`, there is a file in `/tcp` for every server, such as `/tcp/example.com:80` and `/tcp/127.0.0.1:80`. An IPv6 address needs brackets: `/tcp/[::1]:80`. The directory is always empty when it is listed. If the name is not `HOST:PORT` with a valid port, `open()` fails with `ENOENT`.

**Experimental:** the names of the files in this directory can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental). With `dst` and `port`, there are no such names, and nothing changes.

The names are looked up one after the other. So if a DNS server does not answer, the other names of this directory have to wait. An address does not need this.

To also accept connections, use the driver [`net`](net.md).

## Functions

Each time that the file is opened, it is a new connection.

| Function | What it does |
|----------|--------------|
| `open()` | Waits until the connection is established. Open it for reading and writing (`O_RDWR`) to use both directions |
| `open()` with `O_NONBLOCK` | Does not wait. See [without waiting](#without-waiting) |
| `read()`, `recv()` | Waits for data, and returns what there is. Returns 0 at the end, when the server has closed the connection and everything was read |
| `write()`, `send()` | Sends the data. If the buffers of the system are full, it waits until there is room. It can write only a part, so [write in a loop](stream.md#write-everything) |
| `read()`, `write()` with `O_NONBLOCK` | Fail with `EAGAIN` instead of waiting |
| `poll()` | It can be read if there is data, or at the end. It can be written if there is room in the buffers of the system |
| `shutdown()` | Ends only one direction, or both. With `SHUT_WR`, the server reads the rest and then the end, and can still answer. See [Zephyr](#zephyr) |
| `close()` | Ends the connection. It never waits. The system still sends what was written |
| `stat()`, `fstat()` | A socket, with the size 0 |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `ftruncate()` | Fails with `EINVAL` |

It is a stream of bytes. A read can return a part of what the server wrote, or more than one of its writes together.

The flags of `recv()` are not supported: it fails with `ENOTSUP`.

The connections between containers of the same device, with the drivers [`stream`](stream.md) and [`pipe`](pipe.md), work in the same way, and do not need the network.

### Without waiting

With `O_NONBLOCK`, `open()` returns before the connection is established:

- Until then, `read()` and `write()` fail with `EAGAIN`, and `poll()` waits.
- When the connection is ready, `poll()` says that the file can be written.
- If the connection failed, `poll()` returns too. Then `read()` and `write()` fail with the reason.

`open()` can also fail immediately, if the reason is already known.

## Errors

`open()` fails with these. With `O_NONBLOCK`, also the first `read()` or `write()`:

| Error          | Reason |
|----------------|--------|
| `EHOSTUNREACH` | The name does not exist or cannot be resolved, or there is no way to the server |
| `ECONNREFUSED` | Nobody listens on this port |
| `ETIMEDOUT`    | The server does not answer. The system decides how long this takes: on Linux, about 2 minutes |
| `ENETUNREACH`  | There is no network |
| `EMFILE`       | Too many files or [connections](tcp_server.md#limits) are open, or the system has no more threads |
| `ENODEV`       | There is no such [network interface](tcp_server.md#one-network-interface) now |

On a connection that worked before:

| Function         | Error        | Reason |
|------------------|--------------|--------|
| `read()`, `write()` | `ECONNRESET` | The server ended the connection without closing it |
| `read()`, `write()` | `ETIMEDOUT` | The server has [disappeared](#limits) |
| `write()`        | `EPIPE`      | The connection is closed. There is no signal `SIGPIPE` |
| `shutdown()`     | `ENOTCONN`   | It is not connected |
| `read()`, `write()` | `EAGAIN`  | Only with `O_NONBLOCK` |

## Security

- With `dst` and `port`, the container only reaches this server. It cannot choose another one, or another port.
- Without them, it can reach everything that the device can reach, also services that only listen on the device itself, such as `127.0.0.1`.
- There is no encryption. Everybody on the way can read and change the data.

## Limits

- `read()` waits for as long as the server is there. If the server disappears without closing the connection, for example because it lost its power, `read()` fails with `ETIMEDOUT` after about two minutes: Ocre enables TCP keepalive, as for a [server](tcp_server.md#a-connection). If something that the container wrote did not arrive, the system decides how long it tries: on Linux, about 15 minutes. To notice it earlier, use `poll()` with a time limit. On Zephyr, this needs `CONFIG_NET_TCP_KEEPALIVE`, which the driver enables by default.
- It is only for connections to a server. To accept connections, use the driver [`tcp_server`](tcp_server.md).
- Each option `-D` can have up to 256 connections at the same time on Linux. On Zephyr and NuttX, it is `CONFIG_OCRE_VFS_TCP_SOCKETS`, which is 5. If there are more, `open()` fails with `EMFILE`.

## Example

This program downloads a page with HTTP, and prints the first line of the answer. It waits at most 5 seconds each time. Save it as `get.c`:

<!-- file: get.c -->

```c
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SERVER "/net/server"

/* Returns 0 when the file is ready, or -1 with the reason in errno */

static int wait_for(int fd, short events)
{
	struct pollfd file = {.fd = fd, .events = events};
	int count = poll(&file, 1, 5000);

	if (!count) {
		errno = ETIMEDOUT;
	}

	return count > 0 ? 0 : -1;
}

static int failed(void)
{
	perror(SERVER);

	return 1;
}

int main(int argc, char *argv[])
{
	char text[512];
	size_t size = 0;

	int fd = open(SERVER, O_RDWR | O_NONBLOCK);
	if (fd < 0 || wait_for(fd, POLLOUT)) {
		return failed();
	}

	/* If the connection failed, this tells it. The request is short, so it is written at once. */

	int len = snprintf(text, sizeof(text), "GET %s HTTP/1.0\r\n\r\n", argc > 1 ? argv[1] : "/");
	if (write(fd, text, len) != len) {
		return failed();
	}

	/* The line can arrive in several parts */

	while (size < sizeof(text) - 1 && !memchr(text, '\n', size)) {
		if (wait_for(fd, POLLIN)) {
			return failed();
		}

		ssize_t part = read(fd, text + size, sizeof(text) - 1 - size);
		if (part < 0) {
			return failed();
		}

		if (!part) {
			break;
		}

		size += part;
	}

	text[size] = '\0';
	printf("%.*s\n", (int)strcspn(text, "\r\n"), text);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o get.wasm get.c
```

To try it, use the web server of the [first example](../README.md#the-first-example):

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=8000 get.wasm /get.wasm
```

```
HTTP/1.0 200 OK
```

If nobody listens there:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=1 get.wasm
```

```
/net/server: Connection refused
```

## Zephyr

- The firmware has to configure its network, as for the capability [`networking`](../../ZephyrConfiguration.md#networking). This capability is not needed for the driver.
- To use names, also configure DNS, with `CONFIG_DNS_RESOLVER`. The driver enables it by default.
- With the default number of network buffers (`CONFIG_NET_PKT_TX_COUNT`, `CONFIG_NET_BUF_TX_COUNT` and the ones for RX), it can be very slow. A write can then wait up to `CONFIG_NET_TCP_PKT_ALLOC_TIMEOUT` (100 ms by default), also with `O_NONBLOCK`.
- `shutdown()` cannot close only the direction that writes, because the sockets of Zephyr do not support it.
- For each path, there can be one more thread while the address of a name is looked up. For all the connections together, also the ones of `tcp_server` and `net`, there is another one. Check the [limits](../../ZephyrConfiguration.md#limits).

## NuttX

- To use names, NuttX needs its DNS client, `CONFIG_NETDB_DNSCLIENT`, and the address of a server. Numbers always work.
- The connections count for the [limit](../../GetStartedNuttx.md#options) of all the programs together.
