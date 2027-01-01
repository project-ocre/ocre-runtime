<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# stream

Connections between containers. One container is the *server*: it accepts the connections of its *clients*, and can talk to several of them at the same time. For a client, the connection is only a file. Use it for questions and answers, such as a database, and for data that must arrive complete. The containers do not need the network. If there are only two containers, the driver [`pipe`](pipe.md) is simpler, and it does not matter which one starts first.

It works on Linux, NuttX and Zephyr. On the last two, [less data and fewer clients](#differences-between-the-systems) are possible. <!-- only: nuttx, zephyr -->

**Nothing is dropped.** If one side is slow, the other one waits. But a `write()` that returns only means that the data is in the buffer of the connection, as with TCP. It does not mean that the other program has read it: that program can still end before. If your program has to be sure, the other side has to answer, for example with `ok` after it saved the data. Without this answer, connect again and send it again.

To talk to a program on another device, use the drivers [`tcp_client`](tcp_client.md) and [`tcp_server`](tcp_server.md): their files work in the same way. To send values to everybody who is interested, use [`messages`](messages.md).

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) depends on the options: [`connection`](../protocols/connection.md) for a client and [`server`](../protocols/server.md) for the server. With `packet`, they are [`packets`](../protocols/packets.md) and [`packet-server`](../protocols/packet-server.md).

## Options

```
-D PATH=stream,name=NAME[,bus=NAME][,packet],server
-D PATH=stream,name=NAME[,bus=NAME][,packet]
```

| Option      | What it does |
|-------------|--------------|
| `name=NAME` | The name of the server. The clients have the same one. It is always needed |
| `server`    | The file is the server. Without it, it is a client |
| `bus=NAME`  | Only containers with the same bus reach each other. Without it, the bus is `default` |
| `packet`    | Each `write()` is one [packet](#packets). Both sides need it |

A name has up to 64 characters: lowercase letters, digits, `.`, `_` and `-`. It cannot begin with a `.` or a `-`. Except for the length, these are the rules for the names of containers too.

A [topic](messages.md) with the same name is something else, also on the same bus.

## Functions

### The server

| Function | What it does |
|----------|--------------|
| `open()` | Starts the server. From now on, clients can connect |
| `accept()` | Waits for the next client, and returns a new file for it. With `O_NONBLOCK`, it fails with `EAGAIN` if there is none |
| `poll()` | It can be read if a client waits for `accept()` |
| `close()` | Ends the server. The connections that it has accepted continue |

### A connection

This is what `open()` returns in a client, and `accept()` in the server. Both sides can do the same:

| Function | What it does |
|----------|--------------|
| `open()` | Connects. It does not wait until the server calls `accept()` |
| `read()`, `recv()` | Waits for data, and returns what there is. Returns 0 at the end, when the other side has closed the connection and everything was read |
| `write()`, `send()` | Puts the data into the buffer. If it is full, waits for the other side. [It can write only a part](#write-everything) |
| `read()`, `write()` with `O_NONBLOCK` | Fail with `EAGAIN` instead of waiting |
| `poll()` | It can be read if there is data, or at the end. It can be written if there is room in the buffer, or if `write()` would fail with `EPIPE` |
| `shutdown()` | Ends only one direction. With `SHUT_WR`, the other side reads the rest and then the end, and can still answer |
| `close()` | Ends the connection. The other side can still read what is in the buffer |
| `stat()`, `fstat()` | A socket |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |

- **A server listens from its `open()` until its `close()`.** It is not enough that its container runs. If nobody listens, `open()` of a client fails immediately with `ECONNREFUSED`. A client that can start first has to try again.
- **Up to 4 clients can wait for `accept()`.** They can already write. If there are more, they wait in `open()`. With `O_NONBLOCK`, `open()` returns the file at once, and `read()` and `write()` fail with `EAGAIN` until it is connected. Use `poll()` to wait for this.
- **A container that is paused** still listens, and keeps its connections. The others wait when the buffers are full.
- **If a container ends or is killed,** its connections end too. The other side can read the rest. After a restart, the clients have to open the file again.
- There can only be one server with the same name on a bus. If two of them start in the same moment, both can fail with `EADDRINUSE`.

### Write everything

Without `packet`, `write()` can return less than what it got, as for every socket. Then the rest is not in the buffer yet. Write it in a loop:

```c
while (size > 0) {
	ssize_t written = write(fd, data, size);

	if (written < 0) {
		return -1;
	}

	data += written;
	size -= written;
}
```

Also `read()` returns what there is, which can be a part of what the other side wrote with one `write()`, or several of them together. So both programs need a rule to know where something ends, such as the end of the line. Or use packets.

The functions of `stdio.h`, such as `fprintf()` and `fflush()`, already write everything.

### Packets

With the option `packet`, one `write()` is one packet, of 1 to 1024 bytes, and each `read()` returns exactly one. A packet is written completely or not at all. If the buffer of `read()` is too small, it fails with `EMSGSIZE`, and the packet is still there. Several buffers of `writev()` are one packet.

If the other side ends only its reading, with `SHUT_RD`, and the buffer is full, `poll()` on Linux does not tell this. But `write()` fails with `EPIPE`, as without packets.

### If the other side does not read everything

If one side closes the connection, or is killed, before it read everything, the other side reads the rest first. After it, `read()` fails once with `ECONNRESET`, and then it returns 0. Without `ECONNRESET`, the other program has read everything that was sent.

A client that was still waiting for `accept()` when the server ended also gets `ECONNRESET`.

## Errors

| Function  | Error          | Reason |
|-----------|----------------|--------|
| `open()`  | `ECONNREFUSED` | A client: nobody listens. With `O_NONBLOCK`, also `read()` and `write()`, if the server ended while [too many clients](#a-connection) were waiting, and this one was not connected yet |
| `open()`  | `EADDRINUSE`   | A server: there is already one with this name |
| `open()`  | `EPROTOTYPE`   | A client: only one of the two sides has the option `packet` |
| `open()`  | `ENOMEM`       | There is no memory for the connection |
| `accept()` | `EINVAL`      | The file is not a server |
| `accept()` | `EMFILE`      | Too many files are open. The client still waits |
| `read()`, `write()`, `shutdown()` | `ENOTCONN` | The file is a server. Use the file that `accept()` returns |
| `shutdown()` | `ENOTCONN` | A client that was opened with `O_NONBLOCK`, and is not connected yet |
| `read()`  | `ECONNRESET`   | The other side ended, and [did not read everything](#if-the-other-side-does-not-read-everything) |
| `write()` | `EPIPE`        | The other side ended, or does not want to read more. There is no signal |
| `write()` | `EMSGSIZE`     | The packet has more than 1024 bytes |
| `read()`  | `EMSGSIZE`     | The buffer is too small for the packet. The next read gets the same one |
| `read()`, `write()`, `accept()` | `EAGAIN` | Only with `O_NONBLOCK` |

## Security

- A container only reaches the server in its options. It cannot choose another name or bus.
- The server does not know which container a client is. Every container with this name in its options can connect. If a server is only for some of them, give them their own `bus`.
- A client with the option `server` would be the server for all the others, if it starts first. So check who gets this option.
- A bus belongs to a [working directory](../../../how-it-works/StateInformation.md). Containers of two daemons, or of two users with the daemonless program, never reach each other.
- A client can connect and then do nothing. A server with several clients should use `poll()`, and not wait for only one of them.

## Limits

Each open connection is one of the [open files of a container](../Mounting.md#what-the-container-can-do), on both sides. The server file is one more. If there are too many, `accept()` fails with `EMFILE`, and the client continues to wait. How many this are depends on the [system](#differences-between-the-systems).

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Data that can wait, for each direction | Depends on the system, usually about 200 KB. With many small writes, much less | `CONFIG_OCRE_VFS_STREAM_SIZE`, 1024 bytes by default | The same |
| Largest packet | 1024 bytes | The same option, so 1024 bytes by default | The same |
| Clients of a server at the same time, if it opens no other virtual files | 255 | `CONFIG_OCRE_VFS_MAX_FILES` less one, 15 by default | The same |
| Clients that can wait for `accept()`. The next ones wait in `open()` | 4 | `CONFIG_OCRE_VFS_STREAM_QUEUE`, 4 by default | The same |
| Where the data is | A Unix socket for each connection, in the [working directory](../../../how-it-works/StateInformation.md#buses) | Two buffers in the heap for each connection, and about 100 bytes more | The same |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_STREAM`. Enabled by default | The same <!-- only: nuttx, zephyr --> |

**An image that was only tested on Linux can wait forever on NuttX and Zephyr,** if both sides write more than 1024 bytes before they read. So always read what is there, for example with `poll()`, and [write in a loop](#write-everything). An image that has to work everywhere should also not rely on other values than the default ones. <!-- only: nuttx, zephyr -->

On NuttX and Zephyr, a container with 16 open files needs up to 35 KB. To limit this, reduce `CONFIG_OCRE_VFS_STREAM_SIZE` or `CONFIG_OCRE_VFS_MAX_FILES`. <!-- only: nuttx, zephyr -->

## Example

This server adds numbers. For each client, it adds the number that the client sends, and answers with the sum. It serves two clients, and then it ends. Save it as `sum.c`:

<!-- file: sum.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
	int server = open("/dev/sum", O_RDWR);
	int sum = 0;

	if (server < 0) {
		perror("/dev/sum");
		return 1;
	}

	for (int i = 0; i < 2; i++) {
		int client = accept(server, NULL, NULL);

		if (client < 0) {
			perror("accept");
			return 1;
		}

		char text[16] = "";

		if (read(client, text, sizeof(text) - 1) > 0) {
			sum += atoi(text);
			printf("%d more\n", atoi(text));
			dprintf(client, "%d\n", sum);
		}

		close(client);
	}

	return 0;
}
```

The client sends a number, and shows the answer. The server may need a moment to start, so the client tries for two seconds. Save it as `add.c`:

<!-- file: add.c -->

```c
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	int fd = open("/dev/sum", O_RDWR);
	char answer[16];

	for (int i = 0; i < 20 && fd < 0 && errno == ECONNREFUSED; i++) {
		usleep(100000);
		fd = open("/dev/sum", O_RDWR);
	}

	if (fd < 0) {
		perror("/dev/sum");
		return 1;
	}

	dprintf(fd, "%s\n", argc > 1 ? argv[1] : "1");

	ssize_t size = read(fd, answer, sizeof(answer));

	if (size <= 0) {
		printf("There is no answer\n");
		return 1;
	}

	printf("The sum is %.*s", (int)size, answer);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o sum.wasm sum.c
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o add.wasm add.c
ocre-image build -t sum:1.0 -o sum.tar sum.wasm
ocre-image build -t add:1.0 -o add.tar add.wasm
```

Then load `sum.tar` and `add.tar`, as in the [first example](../README.md#the-first-example).

Without the server, nobody listens:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/sum=stream,name=sum add:1.0 5
```

```
/dev/sum: Connection refused
```

Start the server in the background, and then two clients. The first one shows `The sum is 5`, and the second one `The sum is 25`. At the end, this is the output of the server:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n sum -D /dev/sum=stream,name=sum,server sum:1.0
ocre run --rm -D /dev/sum=stream,name=sum add:1.0 5
ocre run --rm -D /dev/sum=stream,name=sum add:1.0 20
ocre logs sum
```

```
5 more
20 more
```

The server has ended. Remove its container with `ocre rm sum`.
