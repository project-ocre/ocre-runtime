<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# timer

A file that can be read each time that a timer expires. Use it to do something regularly, or to wait for a timer and for other files together with `poll()`. The program does not need to calculate how long to sleep, and it does not drift: if it is slow, it is told how many times the timer expired.

It works on Linux, NuttX and Zephyr. Only the [precision](#differences-between-the-systems) is different. <!-- only: nuttx, zephyr -->

**Experimental:** the format of this file can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`timer`](../protocols/timer.md). If an image needs it, Ocre mounts this driver by itself, without options.

## Options

```
-D PATH=timer[,every=TIME[,after=TIME]|,once=TIME]
```

| Option       | What it does |
|--------------|--------------|
| `every=TIME` | It expires again and again, with this time in between |
| `after=TIME` | Only together with `every`: the first time is after this time instead |
| `once=TIME`  | It expires once, after this time |
| None         | It is not running. The container starts it with [`write()`](#commands) |

A time is a whole number with one of the units `us`, `ms` and `s`, such as `250us` or `10s`. Without a unit, it is in milliseconds. It cannot be 0, and the longest one is 10 years (`315360000s`).

## Functions

Each time that the file is opened, it is another timer. If there is an option, it starts at this moment.

| Function | What it does |
|----------|--------------|
| `open()` | Always works, for reading, for writing or both. `O_APPEND` and `O_TRUNC` have no effect |
| `read()` | Waits until the timer expires. Returns a line with how many times it has expired since the last read, such as `1` and the end of the line |
| `read()` while it is not running | Returns 0, the end of the file. This is also after `once` was read |
| `read()` with `O_NONBLOCK` | If the timer has not expired, fails with `EAGAIN` |
| `write()` | One of the [commands](#commands). It never waits |
| `poll()` | It can be read if the timer has expired, or if it is not running. It can always be written |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device, with the size 0 |
| `ftruncate()` | Fails with `EINVAL` |
| `close()` | Ends the timer |

### Commands

| Write | What it does |
|-------|--------------|
| `every TIME` | Starts it, to expire again and again |
| `every TIME after TIME` | The same, but the first time is different. The second time in the command is the first one that passes |
| `once TIME` | Starts it, to expire once |
| `stop` | Stops it. Whoever waits in `read()` then gets the end of the file |

A time has the same form as in the options, such as `every 10s after 250ms`. There is exactly one space between the words. An end of the line after the command is allowed. A new command replaces the one before, also what has expired and was not read yet.

Each line is one command. If a `write()` has several lines, the first one runs, and the result of `write()` is its size. The C library, and the functions of most languages that write everything, then write the rest again, so the commands run one after the other. With the functions of `stdio.h`, call `fflush()` when a command has to run now. A line has at most 79 bytes.

## Errors

| Function  | Error      | Reason |
|-----------|------------|--------|
| `write()` | `EINVAL`   | It is not a command, a time is not valid, or the line is too long. The timer does not change |
| `read()`  | `EMSGSIZE` | The buffer is too small for the line. The next read gets it. 32 bytes are always enough |
| `read()`  | `EAGAIN`   | Only with `O_NONBLOCK` |

## Limits

- The timer can be late, for example if the system is busy, but it is never early. The next times do not move because of this.
- The number in the line is at most 2147483647 on a processor with 32 bits. The next read gets the rest.

## For anyone who knows timerfd

It works like a `timerfd` of Linux, but with text instead of numbers, and without `timerfd_settime()`. While it is not running, a read returns the end of the file instead of waiting. A program that already uses `timerfd` does not have to change: give it the driver [`timerfd`](timerfd.md).

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Precision | The one of the kernel, much better than 1 ms | One tick of the system clock, 10 ms by default | One tick of the system clock: 10 ms in the simulator and in QEMU, and usually 0.1 ms on a board |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_TIMER`. Enabled by default | The same <!-- only: nuttx, zephyr --> |

With a time that is shorter than the precision, a read waits longer, and the number in the line is larger than 1. For example, with `every=250us` and a tick of 10 ms, it is about 40. So the count is still right, if the program uses this number.

**In the simulator of Zephyr, do not use a time below 1 ms:** the whole simulator stops. It works in QEMU. <!-- only: nuttx, zephyr -->

The options for the length of a tick are `CONFIG_USEC_PER_TICK` on NuttX, and `CONFIG_SYS_CLOCK_TICKS_PER_SEC` on Zephyr. <!-- only: nuttx, zephyr -->

## Example

This program does something regularly, until its time is over. It waits for two timers together: one for the work, and another one for the end. Sockets and the standard input could also be in the same list. Save it as `work.c`:

<!-- file: work.c -->

```c
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{
	int tick = open("/dev/tick", O_RDONLY);
	int end = open("/dev/end", O_WRONLY);
	int total = 0;
	char line[32];

	if (tick < 0 || end < 0) {
		perror("open");
		return 1;
	}

	/* This one has no option, so the program chooses the time. It only waits for it, so it does not read it. */

	if (write(end, "once 1750", 9) < 0) {
		perror("/dev/end");
		return 1;
	}

	struct pollfd files[] = {
		{.fd = tick, .events = POLLIN},
		{.fd = end, .events = POLLIN},
	};

	do {
		if (poll(files, 2, -1) < 0) {
			perror("poll");
			return 1;
		}

		if (files[0].revents) {
			ssize_t len = read(tick, line, sizeof(line) - 1);

			/* Usually 1, or more if the program was too slow */

			line[len > 0 ? len : 0] = '\0';
			total += atoi(line);
		}
	} while (!files[1].revents);

	printf("The timer expired %d times\n", total);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o work.wasm work.c
ocre-image build -t work:1.0 -o work.tar work.wasm
```

Then load `work.tar`, as in the [first example](../README.md#the-first-example).

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/tick=timer,every=500 -D /dev/end=timer work:1.0
```

```
The timer expired 3 times
```
