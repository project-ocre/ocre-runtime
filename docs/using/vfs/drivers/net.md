<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# net

A directory with the whole network. The container chooses the servers that it connects to, and the ports where it listens. It only needs `open()`, `accept()`, `read()` and `write()`, and no library for sockets.

**The container can reach everything that the device can reach,** also services that only listen on the device itself, such as `127.0.0.1`. Its servers [listen on all the addresses](tcp_server.md) of the device. If the container only needs one server or one port, use [`tcp_client`](tcp_client.md) or [`tcp_server`](tcp_server.md) instead.

**The capability `networking` is a short form of it:** `-k networking` does the same as `-D /net=net`. In this version, it also enables the [functions for sockets](../../../containers/WritingContainers.md#network) of the runtime engine, for images that use them.

It works on Linux, NuttX and Zephyr, with the [differences](#differences-between-the-systems) of the two other drivers. <!-- only: nuttx, zephyr -->

**Experimental:** the names of the files in this directory can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental). A connection itself works like a socket, and this does not change.

## Options

```
-D PATH=net[,interface=NAME]
```

| Option           | What it is                                                    |
|------------------|---------------------------------------------------------------|
| `interface=NAME` | Only use this [network interface](tcp_server.md#one-network-interface), for the servers and for the connections. |

The names of servers are looked up by the system, which can use another interface for this.

## The files

If it is mounted in `/net`:

| Path | What it is |
|------|------------|
| `/net/tcp/HOST:PORT` | Each `open()` is a new connection to this server, as with [`tcp_client`](tcp_client.md#functions) |
| `/net/listen/PORT` | `open()` starts a server on this port. Then use `accept()`, as with [`tcp_server`](tcp_server.md#functions) |

- `HOST` is a name or an address. An IPv6 address needs brackets: `/net/tcp/[::1]:80`.
- `PORT` is a number from 1 to 65535.
- `/net`, `/net/tcp` and `/net/listen` are directories. The last two are always empty when they are listed, because there is a file for each possible address.
- UDP is not possible. Use the [functions for sockets](../../../containers/WritingContainers.md#network) for it.

With `-k networking`, the path is always `/net`. It hides a directory `/net` in the root directory or in a mount. With another virtual file or a mount in `/net` itself, the container is not created, as for [every path that is used twice](../Mounting.md#several-virtual-files).

## Errors

The errors are the ones of [`tcp_client`](tcp_client.md#errors) and [`tcp_server`](tcp_server.md#errors), and these:

| Function | Error | Reason |
|----------|-------|--------|
| `open()`, `stat()` | `ENOENT` | It is not one of the paths above, for example because there is no port, or it is not valid |
| `open()` | `EISDIR` | It is a directory, and it was opened for writing |

## Security

- The container can connect to every server that the device can reach, and listen on the ports that it chooses. If it only needs one server or one port, use [`tcp_client`](tcp_client.md#security) or [`tcp_server`](tcp_server.md#security) instead.
- The option `interface` limits it to one network interface.<!-- only: daemon --> On Linux, the daemon can also have [its own network](#several-networks).<!-- end -->
- There is no encryption, and nobody checks who a client is.

## Limits

- All the servers and connections of the directory together count for [one limit](#differences-between-the-systems). The other limits are the ones of [`tcp_server`](tcp_server.md#limits).
- The names of the servers are looked up one after the other. So if a DNS server does not answer, the other names of this container have to wait. An address does not need this.

<!-- only: daemon -->

## Several networks

On Linux, all the containers of a daemon can be in a separate network, which has its own interfaces and addresses. This is a function of the system, a *network namespace*. For example, create one with `ip netns add devices`, and add this to the service of `ocred` with `systemctl edit ocred`:

```ini
[Service]
NetworkNamespacePath=/run/netns/devices
```

Then this is the only network for the daemon, also for `ocre pull`.

<!-- end -->

## Differences between the systems

The connections and the servers have the differences of [`tcp_client`](tcp_client.md#differences-between-the-systems) and [`tcp_server`](tcp_server.md#differences-between-the-systems). For the directory itself:

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Servers and connections of the whole directory | 256 | 5 by default | The same |
| [A network only for the containers](#several-networks) | Yes, with the daemon | No | No <!-- only: daemon --> |

On NuttX and Zephyr, the driver needs `CONFIG_OCRE_VFS_NET`, which is enabled by default with TCP, and on NuttX with IPv4. The number of connections is `CONFIG_OCRE_VFS_NET_SOCKETS`. For all the names of a directory together, there can be one more thread. <!-- only: nuttx, zephyr -->

## Example

This program gets the first line of the answer of a web server. The address of the server is an argument of the container. Save it as `fetch.c`:

<!-- file: fetch.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	char path[128];
	char text[512] = "";

	snprintf(path, sizeof(path), "/net/tcp/%s", argc > 1 ? argv[1] : "example.com:80");

	int fd = open(path, O_RDWR);

	if (fd < 0) {
		perror(path);
		return 1;
	}

	dprintf(fd, "GET /fetch.wasm HTTP/1.0\r\n\r\n");

	/* The line can arrive in several parts */

	for (size_t size = 0; size < sizeof(text) - 1 && !strchr(text, '\n');) {
		ssize_t part = read(fd, text + size, sizeof(text) - 1 - size);

		if (part <= 0) {
			break;
		}

		size += part;
	}

	printf("%.*s\n", (int)strcspn(text, "\r\n"), text);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o fetch.wasm fetch.c
```

To try it, use the web server of the [first example](../README.md#the-first-example):

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -k networking fetch.wasm 127.0.0.1:8000
```

```
HTTP/1.0 200 OK
```

Without the network, there is no such file:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm fetch.wasm example.com:80
```

```
/net/tcp/example.com:80: No such file or directory
```
