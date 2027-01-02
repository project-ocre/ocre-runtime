<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# messages

Files to send messages from one container to others. A *topic* is a file: what one container writes to it reaches all the containers that have it open for reading at this moment. Use it for values and events, such as a temperature or a button. The containers do not need the network, and do not need to know each other.

It works on Linux, NuttX and Zephyr. With the default options, an image does not notice where it is, except for [two details](#differences-between-the-systems). <!-- only: nuttx, zephyr -->

**Experimental:** the format of this file can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) is [`topic`](../protocols/topic.md) with the option `topic`, and [`topics`](../protocols/topics.md) without it.

## Options

```
-D PATH=messages[,topic=NAME][,bus=NAME][,ro][,lost]
-D PATH=messages[,topic=NAME][,bus=NAME],wo
```

| Option       | What it does |
|--------------|--------------|
| `topic=NAME` | The file is this topic. Without it, there is a directory, and the container [chooses the topics](#all-the-topics) |
| `bus=NAME`   | Only containers with the same bus reach each other. Without it, the bus is `default` |
| `ro`         | The container can only read |
| `wo`         | The container can only write. It also cannot find out which topics exist |
| `lost`       | Each read also tells [how many messages were lost](#lost-messages). Not together with `wo` |

A name has up to 64 characters: lowercase letters, digits, `.`, `_` and `-`. It cannot begin with a `.` or a `-`. Except for the length, these are the rules for the names of containers too.

The same topic or bus can be mounted many times, also in one container. It is the same topic, no matter how a container reaches it.

## Functions

| Function | What it does |
|----------|--------------|
| `open()` | Always works, also if nobody else uses the topic. `O_CREAT` is not needed, and has no effect |
| `write()` | Sends one message, of 1 to 1024 bytes, to all the files that have the topic open for reading now. It never waits for them |
| `read()` | Waits for the next message, and returns exactly this one. It never returns the end of the file |
| `read()` with `O_NONBLOCK` | If there is no message, fails with `EAGAIN` |
| `poll()` | It can be read if there is a message. It can always be written |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device, with the size 0. It is the same for all the names, and does not tell who uses them |
| `ftruncate()` | Fails with `EINVAL` |
| `close()` | Messages that were not read are lost |

- Several buffers of `writev()` are one message. With the functions of `stdio.h`, call `fflush()` after each message.
- If nobody has the topic open for reading, the message is lost, and this is not an error. Nothing is saved for anyone who opens it later.
- A container that has the topic open for reading also gets what it sends itself. To talk in both directions, use two topics.
- What a container sends to one topic arrives in the same order. There is no order between the messages of different containers.

### Slow readers

**Each open file has its own queue of 16 messages. If it is full, the oldest one is lost.** So a container that is slow, or paused, only loses its own messages. The others, and who sends, do not notice it.

If a message must never be lost, a topic is not the right thing. Use the driver [`stream`](stream.md): there, the program that writes waits for the one that reads.

### Lost messages

With the option `lost`, each `read()` returns one more line before the message: how many messages this open file has lost since the last `read()` that returned one. Usually, it is `0`. Here, 4 messages were lost, and the next one is `21.5`:

```
4
21.5
```

- What was sent before the file was opened does not count.
- If the buffer is too small, the number is not lost either.
- The number stays at 4294967295 if there are more.

### All the topics

Without `topic`, the path is a directory. In `/dev/bus`, the file `/dev/bus/temperature` is the topic `temperature`. Every valid name can be opened. A list of the directory only has the topics that some container has open now, for reading or for writing.

The file `.all` in this directory gets the messages of all the topics of the bus, also of the ones that are used for the first time later. This is useful for a log. Each `read()` returns one message, with the name of its topic in the first line, and with `lost`, the number in the second one:

```
temperature
21.5
```

- The rest is the message as it was sent. It can also have more lines.
- It can only be read. It is not in the list of the directory, because it is not a topic.
- It has one queue of 16 messages for all the topics together. The messages of one container are in the order in which it sent them, also if they are for different topics.

### Size of the buffer

A buffer that is large enough for every message has this size:

| | Without `lost` | With `lost` |
|---|---|---|
| A topic | 1024 | 1035 |
| `.all` | 1089 | 1100 |

## Errors

| Function  | Error      | Reason |
|-----------|------------|--------|
| `open()`  | `EROFS`    | For writing with `ro` |
| `open()`  | `EACCES`   | For reading with `wo`, or `.all` for writing without `ro` |
| `open()`, `stat()` | `EINVAL` | The name is not valid |
| `open()`, `stat()` | `ENAMETOOLONG` | The name has more than 64 characters |
| `open()`, `stat()` | `ENOENT` | `.all` with `wo` |
| `open()`, `stat()` | `ENOTDIR` | A topic is not a directory |
| `readdir()` | `EACCES` | With `wo`, because the names could be a secret |
| `write()` | `EMSGSIZE` | The message has more than 1024 bytes |
| `write()` | `ENOMEM`   | There is no memory for the message. Some readers can have got it |
| `write()` | `EBUSY`    | Only on Linux: very many others send to the same reader. The others can have got it |
| `read()`  | `EMSGSIZE` | The buffer is too small. The next read gets the same message |
| `read()`  | `EAGAIN`   | Only with `O_NONBLOCK` |

## Security

- **Give each container only what it needs.** With `topic` and `ro` or `wo`, it cannot read or write anything else. With a whole bus, it can read everything, and write to every topic. Nothing in a message says who sent it.
- **Do not trust what is in a message.** It can be anything, with up to the maximum size. Before a program copies a part of it into a smaller buffer, it has to check the length.
- A container cannot choose its bus, or leave it. If two groups of containers have nothing to do with each other, give each group its own one.
- A bus belongs to a [working directory](../../../how-it-works/StateInformation.md). Containers of two daemons, or of two users with the daemonless program, never reach each other.
- A container can send as fast as it wants. Then the others that read this topic, or `.all`, lose messages, and use the processor to read the rest. This has no effect on other topics.

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Largest message | 1024 bytes | `CONFIG_OCRE_VFS_MESSAGES_SIZE`, 1024 bytes by default | The same |
| Messages that wait for each reader | 16 | `CONFIG_OCRE_VFS_MESSAGES_QUEUE`, 16 by default | The same |
| The number of [`lost`](#lost-messages) | If somebody sends at the same moment, a part of it can come only with a later message | Always exact | The same |
| `write()` can fail with `EBUSY` | If very many others send to the same reader | Never | Never |
| Where the messages are | Each open file is a pipe in the [working directory](../../../how-it-works/StateInformation.md#buses). The file system must support pipes, as most do, but not FAT. The messages are only in memory | In the heap, until all the readers have them, and only once for all the readers of a topic | The same |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_MESSAGES`. Enabled by default | The same <!-- only: nuttx, zephyr --> |

An image that has to work everywhere should not rely on larger values than the default ones. <!-- only: nuttx, zephyr -->

On NuttX and Zephyr, a topic needs at most about 17 KB, if 16 messages of the maximum size wait, and `.all` needs the same again. If the buffer of a `read()` was too small, the message also stays there for the next one. This can be one message more for each open file. A container can open many topics. To limit this, reduce the two options or `CONFIG_OCRE_VFS_MAX_FILES`, or give it only `topic`. <!-- only: nuttx, zephyr -->

## Examples

### A sensor and a display

This program sends a temperature five times each second, for three seconds. Save it as `sensor.c`:

<!-- file: sensor.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int temperature = open("/dev/temperature", O_WRONLY);

	if (temperature < 0) {
		perror("/dev/temperature");
		return 1;
	}

	for (int i = 0; i < 15; i++) {
		if (dprintf(temperature, "21.5") < 0) {
			perror("/dev/temperature");
			return 1;
		}

		usleep(200000);
	}

	return 0;
}
```

Another one shows it, and ends after three messages. Save it as `display.c`:

<!-- file: display.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int temperature = open("/dev/temperature", O_RDONLY);
	char text[1024];

	for (int i = 0; i < 3; i++) {
		ssize_t size = read(temperature, text, sizeof(text));

		if (size < 0) {
			perror("/dev/temperature");
			return 1;
		}

		printf("It is %.*s degrees\n", (int)size, text);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o sensor.wasm sensor.c
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o display.wasm display.c
ocre-image build -t sensor:1.0 -o sensor.tar sensor.wasm
ocre-image build -t display:1.0 -o display.tar display.wasm
```

Then load `sensor.tar` and `display.tar`, as in the [first example](../README.md#the-first-example).

The display starts first, in the background. It is only allowed to read, and the sensor only to write:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n display -D /dev/temperature=messages,topic=temperature,ro display:1.0
ocre run --rm -D /dev/temperature=messages,topic=temperature,wo sensor:1.0
ocre logs display
```

```
It is 21.5 degrees
It is 21.5 degrees
It is 21.5 degrees
```

The display has ended. Remove its container with `ocre rm display`.

### A log

This program shows the next two messages of a whole bus. Save it as `log.c`:

<!-- file: log.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
	int all = open("/dev/bus/.all", O_RDONLY);
	char text[1101];

	for (int i = 0; i < 2; i++) {
		ssize_t size = read(all, text, sizeof(text) - 1);

		if (size < 0) {
			perror("/dev/bus/.all");
			return 1;
		}

		text[size] = '\0';

		/* The topic, how many messages were lost, and the message */

		char *lost = strchr(text, '\n') + 1;
		char *message = strchr(lost, '\n') + 1;

		printf("%.*s: %s (%.*s lost)\n", (int)(lost - text - 1), text, message, (int)(message - lost - 1), lost);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o log.wasm log.c
ocre-image build -t log:1.0 -o log.tar log.wasm
```

Then load `log.tar`, as in the [first example](../README.md#the-first-example).

<!-- run: linux, firmware, nuttx -->

```sh
ocre run -d -n log -D /dev/bus=messages,ro,lost log:1.0
ocre run --rm -D /dev/temperature=messages,topic=temperature,wo sensor:1.0
ocre logs log
```

```
temperature: 21.5 (0 lost)
temperature: 21.5 (0 lost)
```

Remove the container that ran in the background with `ocre rm log`.
