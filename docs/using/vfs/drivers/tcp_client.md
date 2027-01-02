<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# tcp_client

A file that is a connection to a server. The container can talk to this server, and to nothing else. It does not need the capability `networking`, the library for sockets, or the address of the server.

If the container has to choose its servers, use the driver [`net`](net.md) with the option `connect`.

It works on Linux, NuttX and Zephyr, with some [differences](#differences-between-the-systems). <!-- only: nuttx, zephyr -->

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`connection`](../protocols/connection.md).

## Options

```
-D PATH=tcp_client,dst=HOST,port=PORT[,interface=NAME]
```

| Option      | What it is                                     |
|-------------|------------------------------------------------|
| `dst=HOST`  | The server: a name, or an address. An address for IPv6 can have brackets, `[::1]` or `::1`. Needed |
| `port=PORT` | The port, from 1 to 65535. Needed              |
| `interface=NAME` | Only connect through this [network interface](tcp_server.md#one-network-interface). The name of the server is looked up by the system, which can use another interface for this |

Ocre does not look for the server when the container is created. It does this each time that the file is opened. If a name has several addresses, it tries one after the other.

## Functions

Each time that the file is opened, it is a new connection.

| Function | What it does |
|----------|--------------|
| `open()` | Waits until the connection is established. Open it for reading and writing (`O_RDWR`) to use both directions |
| `open()` with `O_NONBLOCK` | Does not wait for the connection. See [without waiting](#without-waiting) |
| `read()`, `recv()` | Waits for data, and returns what there is. Returns 0 at the end, when the server has closed the connection and everything was read |
| `write()`, `send()` | Sends the data at once, also if it is only a little (`TCP_NODELAY`). If the buffers of the system are full, it waits until there is room. It can write only a part, so [write in a loop](stream.md#write-everything) |
| `read()`, `write()` with `O_NONBLOCK` | Fail with `EAGAIN` instead of waiting |
| `poll()` | It can be read if there is data, or at the end. It can be written if there is room in the buffers of the system |
| `shutdown()` | Ends only one direction, or both. With `SHUT_WR`, the server reads the rest and then the end, and can still answer.<!-- only: zephyr --> On Zephyr, this is [not possible](#differences-between-the-systems)<!-- end --> |
| `close()` | Ends the connection. It never waits. The system still sends what was written, but only if you have [read everything](#limits) before |
| `stat()`, `fstat()` | A socket, with the size 0 |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `ftruncate()` | Fails with `EINVAL` |

It is a stream of bytes. A read can return a part of what the server wrote, or more than one of its writes together.

Because each small `write()` is sent at once, many of them need more packets than one large one. Use a buffer, or `writev()`.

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

- The container only reaches this server. It cannot choose another one, or another port.
- There is no encryption. Everybody on the way can read and change the data.

## Limits

- **Before `close()`, read everything that the server has sent.** Otherwise, the system can reset the connection, and the server loses the end of what you wrote. If you do not know if something more comes, use `shutdown()` with `SHUT_WR`, and read until the end.<!-- only: zephyr --> On Zephyr, this is [not possible](#differences-between-the-systems), so the protocol has to tell when the answer is complete.<!-- end -->
- `read()` waits for as long as the server is there. If the server disappears without closing the connection, for example because it lost its power, `read()` fails with `ETIMEDOUT` after about two minutes: Ocre enables TCP keepalive, as for a [server](tcp_server.md#a-connection). If something that the container wrote did not arrive, the system decides how long it tries: on Linux, about 15 minutes. To notice it earlier, use `poll()` with a time limit.
- It is only for connections to a server. To accept connections, use the driver [`tcp_server`](tcp_server.md).
- Each option `-D` can only have a part of the connections of the system. If there are more, `open()` fails with `EMFILE`. The number depends on the [system](#differences-between-the-systems).

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Who configures the network | The system | The user or the [application](../../../building/application/NuttxConfiguration.md#networking) | The [application](../../../building/application/ZephyrConfiguration.md#networking) <!-- only: nuttx, zephyr --> |
| Names of servers | Yes | With [options](#options-of-the-systems) | With [options](#options-of-the-systems) |
| The device itself, as `127.0.0.1` or `localhost` | Yes | With an [option](#options-of-the-systems) | Yes, but the name needs an [option](#options-of-the-systems) |
| Connections for each option `-D` | 256 | 5 by default | The same |
| Data that can wait, for each direction | Much, often some megabytes | Usually only some KB | The same |
| `shutdown()` | Yes | Yes | Only with `SHUT_RD`. The others fail with `ENOTSUP` |
| `write()` after `read()` has failed with `ECONNRESET` | Fails with `EPIPE` | The same | Fails with `ENOTCONN` |
| `write()` with `O_NONBLOCK` | Never waits | Can wait up to 3 seconds if a [device does not answer](#a-device-that-does-not-answer-on-nuttx) | Can wait up to 100 ms |
| Notices a server that has [disappeared](#limits) | Yes | Yes, but this was not tested in the simulator | Yes, with an [option](#options-of-the-systems) |

**A program that ends its request with `shutdown()` does not work on Zephyr.** Use a protocol that says how long the request is, as HTTP does. <!-- only: nuttx, zephyr -->

The capability `networking` is not needed for the driver, on any system. <!-- only: nuttx, zephyr -->

<!-- only: nuttx, zephyr -->

### A device that does not answer on NuttX

If the server is a device in the local network that does not answer, for example because it is switched off, `open()` and `write()` can wait up to 3 seconds on our boards with NuttX, **also with `O_NONBLOCK`**. The reason is that NuttX first asks for the hardware address of the device, and waits for the answer. For a server in another network, this device is the router. During this time, the other virtual files of the container wait too, and so does `ocre kill`.

`CONFIG_ARP_SEND_MAXTRIES` and `CONFIG_ARP_SEND_DELAYMSEC` are how often NuttX asks, and how long it waits each time. Our firmware has 15 times 200 ms, because a device with Wi-Fi that saves power can need so long. With the defaults of NuttX, it is 0.1 seconds, but then the first connection to such a device can fail.

### Options of the systems

On Linux, the driver is always there, and there is nothing to configure.

| | NuttX | Zephyr |
|---|---|---|
| The driver | `CONFIG_OCRE_VFS_TCP_CLIENT`. Enabled by default with TCP and IPv4 | The same option. Enabled by default with TCP |
| Connections for each option `-D` | `CONFIG_OCRE_VFS_NET_SOCKETS`. They also count for the [limit](../../../building/application/NuttxConfiguration.md#limits) of all the programs | The same option. They also count for the [limits](../../../building/application/ZephyrConfiguration.md#limits) of all the containers and the application together |
| Names of servers. They also need the address of a DNS server, but numbers always work | `CONFIG_NETDB_DNSCLIENT` | `CONFIG_DNS_RESOLVER`, which the driver enables by default |
| `127.0.0.1` and `localhost` | `CONFIG_NET_LOOPBACK`, which our firmware has. Without it, use the address of the device. In the simulator, `127.0.0.1` is the computer | Nothing for `127.0.0.1`. The name needs `CONFIG_NET_LOOPBACK`, which our firmware has. In the simulator with [NSOS](../../../building/boards/zephyr/simulator.md#network), it is the computer |
| Notice a server that has disappeared | `CONFIG_NET_TCP_KEEPALIVE`, which the driver enables | The same option, which the driver enables by default |

On Zephyr, `CONFIG_NET_TCP_PKT_ALLOC_TIMEOUT` is how long a `write()` with `O_NONBLOCK` can wait. The connection can be very slow with the default number of network buffers: `CONFIG_NET_PKT_TX_COUNT`, `CONFIG_NET_BUF_TX_COUNT` and the ones for RX. There can also be one more thread for each path of `tcp_client`, and up to `CONFIG_OCRE_VFS_NET_LOOKUPS` for each one of `net`, while the address of a name is looked up, and another one for all the connections together, also the ones of `tcp_server` and `net`.

<!-- end -->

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
	if (fd < 0) {
		return failed();
	}

	/* If the connection failed, write() tells it. EAGAIN means to wait again: on a small device, another connection
	 * can have used the memory for this in the meantime. */

	int len = snprintf(text, sizeof(text), "GET %s HTTP/1.0\r\n\r\n", argc > 1 ? argv[1] : "/");
	int written = 0;

	while (written < len) {
		if (wait_for(fd, POLLOUT)) {
			return failed();
		}

		ssize_t part = write(fd, text + written, len - written);
		if (part < 0 && errno != EAGAIN) {
			return failed();
		}

		written += part > 0 ? part : 0;
	}

	/* The line can arrive in several parts */

	while (size < sizeof(text) - 1 && !memchr(text, '\n', size)) {
		if (wait_for(fd, POLLIN)) {
			return failed();
		}

		ssize_t part = read(fd, text + size, sizeof(text) - 1 - size);
		if (part < 0 && errno == EAGAIN) {
			continue;
		}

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
ocre-image build -t get:1.0 -o get.tar get.wasm
```

Then load `get.tar`, as in the [first example](../README.md#the-first-example).

To try it, a web server must run in the directory of `get.wasm`. If there is none yet, start it in another terminal:

```sh
python3 -m http.server 8000
```

For a board or for QEMU, replace `127.0.0.1` in the next command with the address of your computer. <!-- only: nuttx, zephyr -->

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=8000 get:1.0 /get.wasm
```

```
HTTP/1.0 200 OK
```

If nobody listens there:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=1 get:1.0
```

```
/net/server: Connection refused
```
