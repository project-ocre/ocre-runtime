<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# tcp_server

A file that accepts connections from the network. The container is a server on the port that you choose, and can do nothing else with the network. It does not need the capability `networking`, or the library for sockets. It can serve several clients at the same time.

**The server listens on all the addresses of the device,** as most servers do. So everybody who can reach the device can connect, unless a firewall prevents it. Use the option [`interface`](#one-network-interface) to only accept connections from one network. With `interface=lo`<!-- only: nuttx, zephyr --> on Linux and NuttX<!-- end -->, only programs of the same device can connect.

It works on Linux, NuttX and Zephyr, with some [differences](#differences-between-the-systems). <!-- only: nuttx, zephyr -->

If the clients are only containers of the same device, use the driver [`stream`](stream.md): its server works in the same way, and does not need the network.

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`server`](../protocols/server.md).

## Options

```
-D PATH=tcp_server,port=PORT[,interface=NAME]
```

| Option           | What it is                                                    |
|------------------|---------------------------------------------------------------|
| `port=PORT`      | The port, from 1 to 65535. Needed                             |
| `interface=NAME` | Only accept connections from this [network interface](#one-network-interface) |

### One network interface

With `interface=eth0`, the server only gets the connections that arrive at the interface `eth0`. For the others, nobody listens.

| System | What it needs |
|--------|---------------|
| Linux  | Nothing since Linux 5.7. With an older kernel, Ocre needs the capability `CAP_NET_RAW`, for example as `root`. `ip link` shows the names |
| NuttX  | `CONFIG_NET_BINDTODEVICE`, which the driver enables. `ifconfig` shows the names, such as `eth0`, `wlan0` or `lo`. In the simulator, they are the ones of the computer <!-- only: nuttx, zephyr --> |
| Zephyr | `CONFIG_NET_INTERFACE_NAME`, which is enabled by default. `net iface` shows the names, such as `eth0` or `wlan0`, and `lo` with `CONFIG_NET_LOOPBACK`. It does not work in the simulator with `CONFIG_NET_NATIVE_OFFLOADED_SOCKETS` <!-- only: nuttx, zephyr --> |

If the system cannot do it, the container is not created, and the message says why. If there is only no interface with this name, there is a warning, because it can appear later. Until then, `open()` fails with `ENODEV`.

## Functions

### The server

| Function | What it does |
|----------|--------------|
| `open()` | Starts the server. From now on, clients can connect |
| `accept()` | Waits for the next client, and returns a new file for it. With `O_NONBLOCK`, it fails with `EAGAIN` if there is none |
| `poll()` | It can be read if a client waits for `accept()` |
| `close()` | Ends the server. The connections that it has accepted continue |
| `stat()`, `fstat()` | A socket |

Before `accept()`, a client is already connected and can send data. How many of them can wait depends on the [limits](#limits). `accept()` does not tell the address of the client. The driver [`net`](net.md#sockets-the-own-and-the-other-address) does: `-D /net=net,listen=PORT` allows the same port, and nothing else.

If the container is paused, the clients still connect, and wait until it continues.

### A connection

The file that `accept()` returns works as [the one of a client](tcp_client.md#functions): `read()`, `write()`, `poll()` and `shutdown()` do the same, and fail with the same errors. A small `write()` is sent at once here too.

If a client disappears without closing the connection, for example because it lost its power, `read()` and `write()` fail with `ETIMEDOUT` after about two minutes. Ocre enables TCP keepalive for this: if nothing arrives for one minute, the system asks the other side. So these clients do not use up the connections of the server. If something that the container wrote did not arrive, it takes longer: the system decides how long it tries, on Linux about 15 minutes.

## Errors

| Function | Error | Reason |
|----------|-------|--------|
| `open()` | `EADDRINUSE` | Another container or program already listens on this port |
| `open()` | `EACCES` | On Linux, the user must not use this port |
| `open()` | `ENODEV` | There is no such [network interface](#one-network-interface) now |
| `open()`, `accept()` | `EMFILE` | There are too many files or [connections](#limits). A client that waits is not lost |
| `accept()` | `EINVAL` | The file is a connection, and not the server |
| `read()`, `write()`, `shutdown()` | `ENOTCONN` | The file is the server. Use the one that `accept()` returns |

Ocre does not check the port when the container is created. So two containers can have the same port, if they do not use it at the same time. When a container ends, its port is free at once, and it can start again.

## Security

- The container only listens on this port. It cannot connect to anybody, or choose another port.
- There is no encryption, and nobody checks who the client is. This is a task of the program, or of another program before it.
- What a client sends can be anything.
- A client can connect and then do nothing. So use `poll()`, and do not wait for only one client. Close a connection that is not used for too long.

## Limits

All the containers and the rest of the system share the connections. So each option `-D` can only have a part of them, and only some clients can wait for `accept()`. How many this are depends on the [system](#differences-between-the-systems). Each connection is also one of the [open files of the container](../Mounting.md#what-the-container-can-do).

If there are too many, `accept()` fails with `EMFILE`, and the client continues to wait. `poll()` still says that there is a client. So close a connection first, or do not wait for the server until then.

If nobody can wait anymore, the system of the client tries it again after some time.<!-- only: nuttx --> If several clients connect at the same moment, NuttX can also end the connection of a client for which there is no place. This client gets `ECONNRESET`, and has to connect again.<!-- end -->

## Differences between the systems

A connection has the differences of [`tcp_client`](tcp_client.md#differences-between-the-systems). For the server:

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Ports below 1024 | Only for `root` | Yes | Yes |
| IPv4 and IPv6 | Both | Only IPv4, also if NuttX has IPv6 | Both by default |
| The server and its connections, for each option `-D` | 256 | 5 by default: the server and 4 clients | The same |
| Clients that wait for `accept()` | 128 | 2 by default | The same |
| All the open files of the container | 256 | 16 by default | The same |
| A client ends only the direction in which it writes, and waits for the answer | It gets the answer | It gets the answer, but not in the simulator | The whole connection ends, and the answer is lost |

Web browsers do not end only one direction.

<!-- only: nuttx, zephyr -->

### Options of the systems

On Linux, the driver is always there, and there is nothing to configure. On NuttX and Zephyr, also check the [options for a connection](tcp_client.md#options-of-the-systems).

| | NuttX | Zephyr |
|---|---|---|
| The driver | `CONFIG_OCRE_VFS_TCP_SERVER`. Enabled by default with TCP and IPv4 | The same option. Enabled by default with TCP |
| The server and its connections | `CONFIG_OCRE_VFS_NET_SOCKETS` | The same |
| Clients that wait | `CONFIG_OCRE_VFS_TCP_QUEUE` | The same |
| Open files | `CONFIG_OCRE_VFS_MAX_FILES` | The same |

On Zephyr, a server for IPv4 and IPv6 needs `CONFIG_NET_IPV4_MAPPING_TO_IPV6`, which the driver enables by default. Without it, it only uses IPv4.

The server, each connection and each client that waits also count for the limits of the system:

- **NuttX:** the [limit](../../../building/application/NuttxConfiguration.md#limits) of all the programs together, and `CONFIG_NET_TCPBACKLOG_CONNS` for the clients that wait for all the servers.
- **Zephyr:** `CONFIG_NET_MAX_CONTEXTS` and `CONFIG_NET_MAX_CONN`. Our firmware has 16 of both, and the default of Zephyr is 6 or less. If there is none left, a new client is refused. Increase them together with `CONFIG_OCRE_VFS_NET_SOCKETS`. A connection that the server has closed still needs one for `CONFIG_NET_TCP_TIME_WAIT_DELAY`, which is 1.5 seconds. If many clients only connect for a short time, a smaller value helps too. Check the other [limits](../../../building/application/ZephyrConfiguration.md#limits) too.

<!-- end -->

## Example

This server answers each request of a web browser with a number. It serves two clients, and then it ends. Save it as `count.c`:

<!-- file: count.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
	int server = open("/net/web", O_RDWR);

	if (server < 0) {
		perror("/net/web");
		return 1;
	}

	for (int i = 1; i <= 2; i++) {
		int client = accept(server, NULL, NULL);

		if (client < 0) {
			perror("accept");
			return 1;
		}

		/* A short request arrives in one part */

		char request[512];

		if (read(client, request, sizeof(request)) > 0) {
			dprintf(client, "HTTP/1.0 200 This is number %d\r\n\r\n", i);
			printf("client %d\n", i);
		}

		close(client);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o count.wasm count.c
ocre-image build -t count:1.0 -o count.tar count.wasm
```

Then load `count.tar`, as in the [first example](../README.md#the-first-example).

The clients use the image `get:1.0` from the page of [`tcp_client`](tcp_client.md#example), in other containers of the same device. Another computer or a web browser can use the address of the device instead.<!-- only: nuttx --> So must the clients on a board with NuttX, if it has no [`127.0.0.1`](tcp_client.md#differences-between-the-systems).<!-- end --> Start the server, and a moment later the clients:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n web -D /net/web=tcp_server,port=8080 count:1.0
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=8080 get:1.0
ocre run --rm -D /net/server=tcp_client,dst=127.0.0.1,port=8080 get:1.0
ocre wait web
ocre logs web
```

```
client 1
client 2
```

The first client shows `HTTP/1.0 200 This is number 1`, and the second one shows number 2. Now the server has ended. Remove its container with `ocre rm web`.

A server with several connections at the same time needs `poll()` for all of them. The server file is one of them: when it can be read, call `accept()`.
