<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# net

A directory with the whole network: TCP, UDP and the addresses of names. The container chooses the servers that it talks to, and the ports where it listens. It only needs `open()`, `accept()`, `read()` and `write()`, and no library for sockets.

**The container can reach everything that the device can reach,** also services that only listen on the device itself, such as `127.0.0.1`. Its servers can listen on all the addresses of the device. The [options](#options) limit what it can do. If it only needs one server or one port for TCP, use [`tcp_client`](tcp_client.md) or [`tcp_server`](tcp_server.md) instead.

**The capability `networking` is a short form of it:** `-k networking` does the same as `-D /net=net`. In this version, it also enables the [functions for sockets](../../../containers/WritingContainers.md#functions-for-sockets) of the runtime engine, for images that use them.

It works on Linux, NuttX and Zephyr, with some [differences](#differences-between-the-systems). There, UDP has to be [enabled in the build](#options-of-the-systems) first, and our firmware does not have it yet. <!-- only: nuttx, zephyr -->

**Experimental:** the names of the files in this directory, and the text that some of them have, can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental). A connection itself works like a socket, and this does not change.

The [protocol](../protocols/README.md) of this directory is [`network`](../protocols/network.md).

## Options

```
-D PATH=net[,connect][,listen[=PORT]][,udp][,interface=NAME]
```

| Option           | What it is                                                    |
|------------------|---------------------------------------------------------------|
| `connect`        | Allow connections to TCP servers                              |
| `listen`, `listen=PORT` | Allow TCP servers in the container, on any port or only on this one |
| `udp`            | Allow UDP, in both directions                                 |
| `interface=NAME` | Only use this [network interface](tcp_server.md#one-network-interface), for TCP and for UDP |

Without `connect`, `listen` and `udp`, everything is allowed. With one or more of them, only this is allowed. For example, with `-D /net=net,connect,udp` the container has no TCP server.

The names of servers are looked up by the system, which can use another interface for this.

## The files

If it is mounted in `/net`:

| Path | What it is | Allowed with |
|------|------------|--------------|
| [`/net/tcp/HOST:PORT`](#tcp-connect-to-a-server) | Each `open()` is a new connection to this server | `connect` |
| [`/net/tcp-listen/PORT`](#tcp-listen-be-a-server) | `open()` starts a server, and `accept()` returns a new file for each client | `listen` |
| [`/net/udp/HOST:PORT`](#udp-talk-to-one-address) | Datagrams to this address, and its answers | `udp` |
| [`/net/udp-listen/PORT`](#udp-listen-talk-to-everybody) | Datagrams from everybody, and to everybody | `udp` |
| [`/net/dns/NAME`](#dns-the-addresses-of-a-name) | A text with the addresses of this name | `connect` or `udp` |
| [`/net/sockets/N`](#sockets-the-own-and-the-other-address) | A text about an open file of this directory: its state and both addresses | Always |

- `HOST` is a name or an address. An IPv6 address needs brackets: `/net/tcp/[::1]:80`. An address of only one link also needs the number of the interface, as in `[fe80::1%2]`.
- `PORT` is a number from 1 to 65535.
- For a server, `PORT` can also be `ADDRESS:PORT`, to [listen on only one address](#one-address-or-a-free-port). The port 0 is a free one.
- **All the addresses have this form,** also the ones that the container reads. So what it reads can be a part of a path.

`/net` and the six names in it are directories. `sockets` lists the files that are open. The others are always empty when they are listed, because there is a file for each possible address. A directory that is not allowed is not in the list.

With `-k networking`, the path is always `/net`. It hides a directory `/net` in the root directory or in a mount. With another virtual file or a mount in `/net` itself, the container is not created, as for [every path that is used twice](../Mounting.md#several-virtual-files).

### tcp: connect to a server

The file works as the one of [`tcp_client`](tcp_client.md#functions), also [without waiting](tcp_client.md#without-waiting), and has the same [errors](tcp_client.md#errors).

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
ocre-image build -t fetch:1.0 -o fetch.tar fetch.wasm
```

Then load `fetch.tar`, as in the [first example](../README.md#the-first-example), and the files of the next examples in the same way.

To try it, a web server must run in the directory of `fetch.wasm`. If there is none yet, start it in another terminal:

```sh
python3 -m http.server 8000
```

For a board or for QEMU, replace `127.0.0.1` in the next command with the address of your computer. <!-- only: nuttx, zephyr -->

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -k networking fetch:1.0 127.0.0.1:8000
```

```
HTTP/1.0 200 OK
```

Without the network, there is no such file:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm fetch:1.0 example.com:80
```

```
/net/tcp/example.com:80: No such file or directory
```

If the options do not allow it, the error is another one:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /net=net,listen fetch:1.0 example.com:80
```

```
/net/tcp/example.com:80: Permission denied
```

### tcp-listen: be a server

The file works as the one of [`tcp_server`](tcp_server.md#functions), and has the same [errors](tcp_server.md#errors). For example, `/net/tcp-listen/8080` accepts connections on the port 8080 of all the addresses of the device. The next [example](#sockets-the-own-and-the-other-address) has a server.

#### One address, or a free port

This is the same for `tcp-listen` and `udp-listen`:

| Path | Who can reach the server |
|------|--------------------------|
| `/net/tcp-listen/8080` | Everybody who can reach the device, with IPv4 or IPv6 |
| `/net/tcp-listen/127.0.0.1:8080` | Only programs of the same device |
| `/net/tcp-listen/192.168.1.7:8080` | Anyone who uses this address of the device. If the device does not have it, `open()` fails with `EADDRNOTAVAIL` |
| `/net/tcp-listen/0.0.0.0:8080` | Everybody, but only with IPv4 |
| `/net/tcp-listen/[::]:8080` | Everybody, but only with IPv6 |
| `/net/tcp-listen/0` | As the first one, on a free port. [`sockets`](#sockets-the-own-and-the-other-address) tells which one it is |

The address has to be a number, and not a name. With the option `listen=PORT`, only this port is possible, on any of the addresses.

### sockets: the own and the other address

Each open file of `tcp`, `tcp-listen`, `udp` and `udp-listen`, and each client that `accept()` returned, has a number. `fstat()` gives it in `st_ino`. The file with this number in `/net/sockets` is a text with three lines, for example:

<!-- not run: this is only the format -->

```text
state connected
local 192.168.1.7:8080
remote 192.168.1.20:47300
```

| Line     | What it is |
|----------|------------|
| `state`  | `connecting`, `connected` or `failed` for a connection, `listening` for a TCP server, and `open` for UDP |
| `local`  | The own address and port. For a server on all the addresses, this is `[::]:8080`, or `0.0.0.0:8080` without IPv6. Empty while there is no socket, for example before the address of a name is known |
| `remote` | The address and port of the other side. Empty for a server, and before the address of a name is known |

- Each new file gets the next number, and no number is used again. A container that starts again goes on with the numbers, so the first one is not always 1.
- The text is the one of the moment when the file was opened. Open it again to see a new state.
- The address of a client is also there after the client has closed the connection.
- After `open()` with `O_NONBLOCK` and `poll()`, `state` tells if there is a connection. The reason of a failure is the error of the next `read()` or `write()`.
- A later version can add more lines. Ignore the ones that you do not know.

This server tells one client its address, and then it ends. The port is an argument of the container. Save it as `who.c`:

<!-- file: who.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* Writes the address of the other side to text. Returns 0, or -1 if it is not there. */

static int get_remote(int fd, char *text, size_t size)
{
	struct stat st;
	char path[48], line[80];
	int result = -1;

	if (fstat(fd, &st)) {
		return -1;
	}

	snprintf(path, sizeof(path), "/net/sockets/%llu", (unsigned long long)st.st_ino);

	FILE *file = fopen(path, "r");

	while (file && fgets(line, sizeof(line), file)) {
		if (!strncmp(line, "remote ", 7)) {
			line[strcspn(line, "\n")] = '\0';
			snprintf(text, size, "%s", line + 7);
			result = 0;
		}
	}

	if (file) {
		fclose(file);
	}

	return result;
}

int main(int argc, char *argv[])
{
	char path[48], remote[80], request[512];

	snprintf(path, sizeof(path), "/net/tcp-listen/%s", argc > 1 ? argv[1] : "8080");

	int server = open(path, O_RDWR);
	int client = server < 0 ? -1 : accept(server, NULL, NULL);

	if (client < 0 || get_remote(client, remote, sizeof(remote))) {
		perror(path);
		return 1;
	}

	/* Without the port, which is after the last ':' */

	*strrchr(remote, ':') = '\0';

	if (read(client, request, sizeof(request)) > 0) {
		dprintf(client, "You are %s\r\n", remote);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o who.wasm who.c
ocre-image build -t who:1.0 -o who.tar who.wasm
```

The client is the image `fetch:1.0` in another container of the same device:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n who -D /net=net,listen=8080 who:1.0 8080
ocre run --rm -D /net=net,connect fetch:1.0 127.0.0.1:8080
```

```
You are 127.0.0.1
```

Then remove the first container with `ocre rm who`.

### udp: talk to one address

`open()` does not send anything, and does not wait, except for the address of a name. If the name has several addresses, the first one that the system can use is taken.

- **One `write()` is one datagram, and one `read()` is one datagram.** They are never cut into two, and never put together.
- If the buffer of `read()` is too small, the rest of this datagram is lost. The next `read()` returns the next datagram.
- Only datagrams from this address arrive. The others are ignored.
- **Nobody tells if a datagram arrives.** It can be lost, arrive twice, or after a later one. So wait for the answer with `poll()` and a time limit, and send it again.
- The file has no end, and no `shutdown()`. An empty datagram cannot be sent.

**Do not use `dprintf()` or `fprintf()`,** because they can write in several parts, and each one would be a datagram. Use `snprintf()`, and then one `write()`.

This program sends a text, and shows the answer. Save it as `query.c`:

<!-- file: query.c -->

```c
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	char path[128], answer[1500];

	if (argc != 3) {
		return 1;
	}

	snprintf(path, sizeof(path), "/net/udp/%s", argv[1]);

	struct pollfd file = {.fd = open(path, O_RDWR), .events = POLLIN};

	if (file.fd < 0) {
		perror(path);
		return 1;
	}

	/* The question or the answer can be lost, so ask again */

	for (int i = 0; i < 5; i++) {
		if (write(file.fd, argv[2], strlen(argv[2])) < 0 || poll(&file, 1, 1000) <= 0) {
			continue;
		}

		ssize_t size = read(file.fd, answer, sizeof(answer));

		if (size >= 0) {
			printf("%.*s\n", (int)size, answer);
			return 0;
		}
	}

	printf("No answer\n");

	return 1;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o query.wasm query.c
ocre-image build -t query:1.0 -o query.tar query.wasm
```

The next section has a server for it.

### udp-listen: talk to everybody

The file gets the datagrams that arrive at this port from everybody, and can send to everybody from the same port. In both directions, **the first line is the address of the other side**, and the data comes after it:

<!-- not run: this is only the format -->

```text
192.168.1.20:47300
hello
```

- `read()` returns this line and one datagram. **The buffer needs 64 bytes more than the largest datagram.** With 64 bytes or less, `read()` fails with `EINVAL`, and nothing is lost.
- `write()` sends one datagram to the address in the line. It has to be a number, and not a name: look it up with [`dns`](#dns-the-addresses-of-a-name) before. What was read can be written back without a change, as an answer.
- Only the line, without data, is an empty datagram.
- With `writev()` and `readv()`, the line and the data can be in different buffers.
- A client that talks to several servers, or that needs the same port for all of them, opens `/net/udp-listen/0`. This is a free port.
- Only one program can have a port. TCP and UDP have different ones, so `/net/tcp-listen/53` and `/net/udp-listen/53` are possible together.

This server sends back what it gets. It serves two datagrams, and then it ends. Save it as `echo.c`:

<!-- file: echo.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	/* The address, and the largest datagram that this program expects */

	char data[64 + 1500];
	char path[48];

	snprintf(path, sizeof(path), "/net/udp-listen/%s", argc > 1 ? argv[1] : "8080");

	int fd = open(path, O_RDWR);

	if (fd < 0) {
		perror(path);
		return 1;
	}

	for (int i = 0; i < 2; i++) {
		ssize_t size = read(fd, data, sizeof(data));

		if (size < 0 || write(fd, data, size) != size) {
			perror(path);
			return 1;
		}
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o echo.wasm echo.c
ocre-image build -t echo:1.0 -o echo.tar echo.wasm
```

<!-- run: linux, udp -->

```sh
ocre run -d -n echo -D /net=net,udp echo:1.0 8080
ocre run --rm -D /net=net,udp query:1.0 127.0.0.1:8080 one
ocre run --rm -D /net=net,udp query:1.0 127.0.0.1:8080 two
```

```
two
```

The first `query:1.0` shows `one`. Then remove the server with `ocre rm echo`.

### dns: the addresses of a name

The file is a text with one address in each line, for IPv4 and for IPv6, in the order in which the system would use them. For example, `/net/dns/example.com` can have this:

<!-- not run: it needs the internet, and the addresses can change -->

```text
192.0.2.10
[2001:db8::10]
```

- To connect to a server, this is not necessary: `/net/tcp/example.com:80` looks up the name, and tries all its addresses. It is for programs that need the address itself, for example for `udp-listen`.
- `open()` waits for the answer. With `O_NONBLOCK`, it does not: `poll()` tells when the text is there, and until then `read()` fails with `EAGAIN`.
- The system decides who knows the name. On Linux, this can also be `/etc/hosts`.
- There are up to 16 addresses.
- The file of an address has this address, and needs no DNS server.<!-- only: nuttx --> With NuttX, an IPv6 address needs `CONFIG_NET_IPv6`, which our firmware does not have.<!-- end --> The program `show.wasm` is the one of [Mounting](../Mounting.md#special-characters):

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -k networking show:1.0 /net/dns/127.0.0.1
```

```
127.0.0.1
```

## Functions

For TCP, check [`tcp_client`](tcp_client.md#functions) and [`tcp_server`](tcp_server.md#functions). For the others:

| Function | UDP | `dns` and `sockets` |
|----------|-----|---------------------|
| `open()` | For reading and writing (`O_RDWR`), or only one of them | Only for reading |
| `read()`, `recv()` | Waits for a datagram | Returns the text, and 0 at its end |
| `write()`, `send()` | Sends a datagram. It does not wait until it arrives | |
| `poll()` | It can be read if there is a datagram, or an error to tell. It can usually be written at once | It can be read when the text is there |
| `accept()` | Fails with `EINVAL` | Fails with `ENOTSOCK` |
| `shutdown()` | Fails with `ENOTCONN` | Fails with `ENOTSOCK` |
| `fstat()` | A socket for datagrams, with its number in `st_ino` | A device |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` | The same |

## Errors

The errors for TCP are the ones of [`tcp_client`](tcp_client.md#errors) and [`tcp_server`](tcp_server.md#errors). These are for the directory:

| Function | Error | Reason |
|----------|-------|--------|
| `open()`, `stat()` | `ENOENT` | It is not one of the [paths](#the-files), for example because there is no port, or it is not valid. In `sockets`: there is no open file with this number |
| `open()`, `stat()` | `EACCES` | The [options](#options) do not allow it. On Linux, also a port that the user must not use |
| `open()` | `EACCES` | A file of `dns` or `sockets` was opened for writing |
| `open()` | `EISDIR` | It is a directory, and it was opened for writing |
| `open()` | `EADDRNOTAVAIL` | The device does not have the address of the server |

For UDP and names:

| Function | Error | Reason |
|----------|-------|--------|
| `open()` of `dns/NAME` | `ENOENT` | The name does not exist, or it has no address. This is an answer of the DNS server<!-- only: nuttx, zephyr -->, but [not on all the systems](#differences-between-the-systems)<!-- end --> |
| `open()` of `dns/NAME` | `EHOSTUNREACH` | There is no answer. Later, it can work |
| `open()` of `udp/HOST:PORT` | `EHOSTUNREACH` | The name does not exist, or it cannot be looked up |
| `open()` of `udp-listen/PORT` | `EADDRINUSE` | Another container or program has this port |
| `open()`, `write()` | `EACCES` | The address is for multicast or broadcast. This is [not possible](#limits) |
| `write()` to `udp-listen` | `EINVAL` | The first line is not a valid address with a port, for example because it has a name |
| `write()` to `udp-listen` | `EAFNOSUPPORT` | The server only has IPv4, and the address is one for IPv6, or the opposite |
| `write()` | `EMSGSIZE` | The datagram is [too large](#differences-between-the-systems). Nothing was sent |
| `read()` of `udp-listen` | `EINVAL` | The buffer has only 64 bytes or less |
| `read()`, `write()` of `udp` | `ECONNREFUSED` | For a datagram that was sent before, the other side has answered that nobody listens there. After this error, the file works as before |
| `read()`, `write()` | `EAGAIN` | Only with `O_NONBLOCK`: there is no datagram, or no room for one |

With `O_NONBLOCK`, the errors of names come with the first `read()` or `write()`, and not with `open()`.

A file of `udp-listen` does not tell that nobody listens at an address, because the next datagram can be for somebody else.

## Security

- **With no option, the container can do everything in the network that a program of the device can do.** Use the [options](#options) to only allow what it needs. For one server or one port with TCP, use [`tcp_client`](tcp_client.md#security) or [`tcp_server`](tcp_server.md#security) instead.
- **With `connect` or `udp`, it can reach every address, and not only the internet.** This includes services in the local network, and the ones on `127.0.0.1` that trust every program of the device. With UDP, these are often services without a password, such as SNMP, TFTP or CoAP. No option limits the addresses.
- **With `udp`, it can send as much as it wants to anybody,** also to who did not ask for it. It can be a server too, for example for DNS or DHCP, and confuse other devices. There is no option for UDP in only one direction.
- **It can send data to somebody else also only with names.** With `connect` or `udp`, a question for a name goes to the DNS server, and the name itself can have the data.
- **It sees** the addresses of names, the ones of its clients, and the own addresses of the device that its connections use. It does not see the sockets of other containers, not even their number.
- The option `interface` limits it to one network interface, except for the questions for names.<!-- only: daemon --> On Linux, the daemon can also have [its own network](#several-networks).<!-- end -->
- There is no encryption, and nobody checks who the other side is. With UDP, everybody can write any address as the sender. So do not trust the address of a datagram, and do not answer with much more data than you got: somebody could use the server to flood another one.

**`-k networking` includes all of this.** If a container only needs a part, use `-D /net=net` with options instead. Then it does not have the functions for sockets of the runtime engine either.

## Limits

- All the servers, connections and UDP files of the directory together count for [one limit](#differences-between-the-systems). If there are too many, `open()` and `accept()` fail with `EMFILE`. The files of `dns` and `sockets` do not count for it. The other limits are the ones of [`tcp_server`](tcp_server.md#limits).
- [Some names](#differences-between-the-systems) can be looked up at the same time. The next ones wait. So a DNS server that does not answer only stops the others if there are more of them. An address does not need this.
- Multicast and broadcast are not possible: `open()` and `write()` fail with `EACCES`. So mDNS and DHCP do not work. The driver only knows the general addresses, such as `224.0.0.251` and `255.255.255.255`. It does not know which one is the broadcast address of a network, such as `192.168.1.255`: there, the system decides.
- Datagrams that nobody reads wait in the system, but not without a limit. Then the new ones are lost.
- The options of sockets, such as `setsockopt()`, do not exist. For TCP, `TCP_NODELAY` is always enabled, so a small `write()` is sent at once. To send a header and its data in one packet, use one `write()` or `writev()`.

<!-- only: daemon -->

## Several networks

On Linux, all the containers of a daemon can be in a separate network, which has its own interfaces and addresses. This is a function of the system, a *network namespace*. For example, create one with `ip netns add devices`, and add this to the service of `ocred` with `systemctl edit ocred`:

```ini
[Service]
NetworkNamespacePath=/run/netns/devices
```

Then this is the only network for the daemon, also for `ocre load URL`.

<!-- end -->

## Differences between the systems

The connections and the servers have the differences of [`tcp_client`](tcp_client.md#differences-between-the-systems) and [`tcp_server`](tcp_server.md#differences-between-the-systems). For the directory itself:

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| UDP | Yes | With an [option](#options-of-the-systems) | With an [option](#options-of-the-systems) |
| TCP, UDP and servers of the whole directory | 256 | 5 by default | The same |
| Names that are looked up at the same time | 4 | 2 by default | The same |
| Names of servers, and `dns` | Yes | With [options](tcp_client.md#options-of-the-systems) | With [options](tcp_client.md#options-of-the-systems) |
| Addresses in a file of `dns` | Up to 16 | 1 by default | 2 for IPv4 and 2 for IPv6 by default |
| `open()` of `dns/NAME`, and the name does not exist | `ENOENT` | `ENOENT`, but also for any other problem, except if the server does not answer in time | `EHOSTUNREACH`, as if there was no answer. So do not try it again without an end |
| `udp-listen/PORT` | IPv4 and IPv6 | Only IPv4. If NuttX has IPv6, datagrams from both arrive, but it can only answer to IPv6 | IPv4 and IPv6 |
| Largest datagram | 65507 bytes | What fits in one packet of the network, usually 1472 bytes | The same |
| Error if a datagram is too large | `EMSGSIZE` | The same | `ENOMEM` |
| Error if there is no buffer to send | `EAGAIN`, only with `O_NONBLOCK` | The same with `CONFIG_NET_UDP_WRITE_BUFFERS`, `ENOMEM` without it | The same as on Linux. If there is no buffer for 1 second, `ENOBUFS`, also without `O_NONBLOCK` |
| Datagrams that wait for `read()` | About 200 KB | [Check this](#udp-on-nuttx-and-zephyr) | [Check this](#udp-on-nuttx-and-zephyr) |
| `ECONNREFUSED` for `udp` | Yes | No, there is only no answer | The same |
| `local` of a file of `udp`, and of a connection in the state `connecting` | The address and the port | The same | Only the port: `0.0.0.0:49152` or `[::]:49152` |
| Error if the device does not have the address of the server | `EADDRNOTAVAIL` | The same | `ENOENT` |
| A server that only listens on `[::1]`, and the network of the device has a router for IPv6 | Works | The same | Nobody reaches it: `ECONNREFUSED`. Use `127.0.0.1` |
| A file of `udp-listen` that sends to its own address and port | It gets the datagram | The same | The datagram is lost |
| No socket is left in the device | `EMFILE` or `ENFILE` | `ENOMEM` | `ENOENT` |
| [A network only for the containers](#several-networks) | Yes, with the daemon | No | No <!-- only: daemon --> |

**A program that sends more than 1472 bytes in a datagram only works on Linux.** Even there, such a datagram is sent in several packets, and is lost if one of them is lost. <!-- only: nuttx, zephyr -->

<!-- only: nuttx, zephyr -->

### Options of the systems

On Linux, everything is always there. On NuttX and Zephyr, also check the options for [connections](tcp_client.md#options-of-the-systems) and [servers](tcp_server.md#options-of-the-systems).

| | NuttX | Zephyr |
|---|---|---|
| The driver | `CONFIG_OCRE_VFS_NET`. Enabled by default with TCP and IPv4 | The same option. Enabled by default with TCP |
| UDP | `CONFIG_OCRE_VFS_NET_UDP`. **Not enabled by default.** It needs `CONFIG_NET_UDP`, and `CONFIG_NET_UDP_NPOLLWAITERS=2` | The same option. **Not enabled by default.** It needs `CONFIG_NET_UDP` |
| TCP, UDP and servers of a directory | `CONFIG_OCRE_VFS_NET_SOCKETS` | The same |
| Names at the same time | `CONFIG_OCRE_VFS_NET_LOOKUPS`. Each one needs a thread while it waits | The same, and `CONFIG_DNS_NUM_CONCUR_QUERIES`, which is for all the containers and the application together, and 4 by default with this driver. If there is no place left, a name fails at once with `EHOSTUNREACH` |
| Addresses of a name | `CONFIG_NETDB_MAX_IPv4ADDR` | `CONFIG_DNS_RESOLVER_AI_MAX_ENTRIES` |
| UDP files of all the programs together | `CONFIG_NET_UDP_PREALLOC_CONNS` | `CONFIG_NET_MAX_CONTEXTS` and `CONFIG_NET_MAX_CONN`, together with TCP |

Without `CONFIG_OCRE_VFS_NET_UDP`, there are no `udp` and `udp-listen`, and the option `udp` is refused.

### UDP on NuttX and Zephyr

UDP is not enabled by default there, and our firmware does not have it, because of two problems in these systems:

- **If a container does not read its UDP files, the datagrams that arrive use the network buffers of the device.** If all of them are used, nothing else has a network, until the container ends or reads them. In the original NuttX and Zephyr, one file is enough for this. With [our corrections for NuttX](../../../contributing/ChangesInNuttx.md), one file can only take a half of the buffers. It is the same with [our version of Zephyr](../../../contributing/ChangesInZephyr.md) and its option `CONFIG_NET_SOCKETS_DGRAM_RX_SHARE`, which our firmware has. But with many of these files, only a few buffers are left for everything else.
- **On NuttX, sending to a device in the local network that does not answer can take up to 3 seconds,** also with `O_NONBLOCK`, as [for TCP](tcp_client.md#a-device-that-does-not-answer-on-nuttx).

If you enable it, only use containers and networks that you trust. The functions for sockets of the runtime engine have the same problems.

<!-- end -->
