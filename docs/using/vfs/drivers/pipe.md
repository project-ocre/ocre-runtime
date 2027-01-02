<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# pipe

A connection between exactly two containers. Both sides are the same: each one opens its file, and then both can read and write. It does not matter which one starts first. Use it for two containers that work together, such as one that reads a sensor and another one that evaluates the data. The containers do not need the network.

It works on Linux, NuttX and Zephyr. On the last two, [less data](#differences-between-the-systems) can wait in it. <!-- only: nuttx, zephyr -->

**What one side writes is kept until the other side reads it, but only while one of the two has the file open.** So if a program writes something and ends before the other container has opened its file, the data is lost. To avoid this, [wait for the other side](#wait-for-the-other-side) before the program ends.

If one container has to talk to several others, use the driver [`stream`](stream.md). To send values to everybody who is interested, use [`messages`](messages.md).

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`connection`](../protocols/connection.md), or [`packets`](../protocols/packets.md) with the option `packet`.

## Options

```
-D PATH=pipe,name=NAME[,bus=NAME][,packet][,ro]
-D PATH=pipe,name=NAME[,bus=NAME][,packet],wo
```

| Option      | What it does |
|-------------|--------------|
| `name=NAME` | The name of the pipe, the same for both sides. It is always needed |
| `bus=NAME`  | Only containers with the same bus reach each other. Without it, the bus is `default` |
| `packet`    | Each `write()` is one [packet](#packets). Both sides need it |
| `ro`        | The container can only read |
| `wo`        | The container can only write |

A name has up to 64 characters: lowercase letters, digits, `.`, `_` and `-`. It cannot begin with a `.` or a `-`. Except for the length, these are the rules for the names of containers too.

A [topic](messages.md) or a [server](stream.md) with the same name is something else, also on the same bus.

## Functions

| Function | What it does |
|----------|--------------|
| `open()` | Opens one side. It does not wait for the other one. If there are already two, it fails with `EBUSY` |
| `read()`, `recv()` | Waits for data, also if the other side is not there yet, and returns what there is. Returns 0 at the end, when the other side has closed the file and everything was read |
| `write()`, `send()` | Puts the data into the buffer. If it is full, waits for the other side. It can write only a part, so [write in a loop](stream.md#write-everything) |
| `read()`, `write()` with `O_NONBLOCK` | Fail with `EAGAIN` instead of waiting |
| `poll()` | It can be read if there is data, or at the end. It can be written if there is room in the buffer, or if `write()` would fail with `EPIPE` |
| `shutdown()` | Ends only one direction. With `SHUT_WR`, the other side reads the rest and then the end, and can still answer. With `SHUT_RD`, what was not read is lost |
| `close()` | Ends the connection. If the other side is there, it can still read what is in the buffer |
| `stat()`, `fstat()` | A socket |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |

- **Only one direction.** If a side opens the file only for reading, or only for writing, the other direction has ended for the other side: a read returns 0, and a write fails with `EPIPE`.
- **If one side ends or is killed,** the other one reads the rest, and then the end. There is no error for what the other side did not read. If your program has to know this, use [`stream`](stream.md#if-the-other-side-does-not-read-everything).
- **Starting again.** The next container that opens the pipe after this gets a new one, also if the other side still has the old one open. That side sees the end of the old one. To continue, it has to close the file and open it again.
- **A container that is paused** keeps its side. The other one waits when the buffer is full.
- As with `stream`, a successful `write()` only means that the data is in the buffer, not that the other program has read it.

### Wait for the other side

End writing, and then read until the end. The read only returns 0 after the other side was there and has closed its file, or ended writing too:

```c
shutdown(fd, SHUT_WR);

while (read(fd, buffer, sizeof(buffer)) > 0) {
}
```

For this, the pipe must be open for reading and writing.

### Packets

With the option `packet`, one `write()` is one packet, of 1 to 1024 bytes, and each `read()` returns exactly one. A packet is written completely or not at all. If the buffer of `read()` is too small, it fails with `EMSGSIZE`, and the packet is still there. Several buffers of `writev()` are one packet.

## Errors

| Function  | Error        | Reason |
|-----------|--------------|--------|
| `open()`  | `EBUSY`      | Both sides of the pipe are already open. Each `open()` takes one, also two in the same container |
| `open()`  | `EPROTOTYPE` | The other side is there, and only one of the two has the option `packet` |
| `open()`  | `EROFS`      | For writing with `ro` |
| `open()`  | `EACCES`     | For reading with `wo` |
| `open()`  | `ENOMEM`     | There is no memory for the buffers |
| `write()` | `EPIPE`      | The other side was there and has left, or it does not read. There is no signal |
| `write()` | `EMSGSIZE`   | The packet has more than 1024 bytes |
| `read()`  | `EMSGSIZE`   | The buffer is too small for the packet. The next read gets the same one |
| `read()`, `write()` | `EAGAIN` | Only with `O_NONBLOCK` |

## Security

- A container only reaches the pipe in its options. It cannot choose another name or bus.
- A container does not know who is on the other side. Every container with this name in its options can be the second one, and then the right one gets `EBUSY`. If this matters, give the two containers their own `bus`.
- With `ro` or `wo`, data can only go in one direction, whatever the program does.
- A bus belongs to a [working directory](../../../how-it-works/StateInformation.md). Containers of two daemons, or of two users with the daemonless program, never reach each other.

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Data that can wait, for each direction | Usually up to 64 KB | `CONFIG_OCRE_VFS_STREAM_SIZE`, 1024 bytes by default. It is the same option as for [`stream`](stream.md#differences-between-the-systems) | The same |
| Largest packet | 1024 bytes | The same option, so 1024 bytes by default | The same |
| The other side opens the pipe and leaves without reading, while the container waits with a full buffer | It notices this after up to one second | It notices this at once | The same |
| Where the data is | Two named pipes in the [working directory](../../../how-it-works/StateInformation.md#buses), one for each direction. The file system must support pipes, as most do, but not FAT. The data is only in memory | Two buffers in the heap, one for each direction | The same |
| What it needs | Up to five file descriptors of the host for each side | The two buffers, and about 100 bytes more | The same |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_PIPE`. Enabled by default | The same <!-- only: nuttx, zephyr --> |

**An image that was only tested on Linux can wait forever on NuttX and Zephyr,** if both sides write more than 1024 bytes before they read. So always read what is there, for example with `poll()`, and [write in a loop](stream.md#write-everything). <!-- only: nuttx, zephyr -->

## Example

One container has a question, and the other one the answer. This one multiplies the numbers that it gets. Save it as `multiply.c`:

<!-- file: multiply.c -->

```c
#include <stdio.h>

int main(void)
{
	FILE *question = fopen("/dev/link", "r+");
	int a, b;

	if (!question) {
		perror("/dev/link");
		return 1;
	}

	if (fscanf(question, "%d %d", &a, &b) == 2) {
		dprintf(fileno(question), "%d\n", a * b);
	}

	fclose(question);

	return 0;
}
```

And this one asks. It writes the question, and then it reads until the other side has closed the pipe. Save it as `question.c`:

<!-- file: question.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
	int fd = open("/dev/link", O_RDWR);
	char answer[16];
	ssize_t size;

	if (fd < 0) {
		perror("/dev/link");
		return 1;
	}

	dprintf(fd, "6 7\n");
	shutdown(fd, SHUT_WR);
	printf("6 * 7 = ");

	while ((size = read(fd, answer, sizeof(answer))) > 0) {
		printf("%.*s", (int)size, answer);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o multiply.wasm multiply.c
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o question.wasm question.c
ocre-image build -t multiply:1.0 -o multiply.tar multiply.wasm
ocre-image build -t question:1.0 -o question.tar question.wasm
```

Then load `multiply.tar` and `question.tar`, as in the [first example](../README.md#the-first-example).

It does not matter which one starts first:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n multiply -D /dev/link=pipe,name=link multiply:1.0
ocre run --rm -D /dev/link=pipe,name=link question:1.0
```

```
6 * 7 = 42
```

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n question -D /dev/link=pipe,name=link question:1.0
ocre run --rm -D /dev/link=pipe,name=link multiply:1.0
ocre wait question
ocre logs question
```

```
6 * 7 = 42
```

Remove the containers that ran in the background with `ocre rm multiply` and `ocre rm question`.
