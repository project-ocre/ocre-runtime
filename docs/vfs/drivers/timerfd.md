<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Driver timerfd

A file that works like a `timerfd` of Linux. Use it for programs that already have `timerfd_create()`, so that they do not have to change. For a new program, the driver [`timer`](timer.md) is simpler: it uses text, and the command that creates the container can start it.

It works in the same way on Linux, Zephyr and NuttX. On the last two, it needs `CONFIG_OCRE_VFS_TIMERFD`, which is enabled by default with `CONFIG_OCRE_VFS`.

WASI has no `timerfd_create()`, so the C library does not have it either. The [Ocre SDK](https://github.com/project-ocre/ocre-sdk) has a library with the functions of `sys/timerfd.h`. It opens `/dev/timerfd`, so the path has to be this one:

| Function | What the library does |
|----------|-----------------------|
| `timerfd_create()` | `open()`, and [chooses the clock](#choose-the-clock) |
| `timerfd_settime()` | [Sets the timer](#set-the-timer) |
| `timerfd_gettime()` | [`fstat()`](#get-the-time-that-is-left) |

The rest is only for who writes such a library for another language, or uses the file without one.

**Experimental:** the functions of `sys/timerfd.h` are the ones of Linux, and do not change. But the [format](#format) that the library uses for the file can still change in a later version of Ocre. Then compile the image again, with the Ocre SDK of that version. Check [stable and experimental](../README.md#stable-and-experimental).

## Options

```
-D /dev/timerfd=timerfd
```

There are no options.

## Functions

Each time that the file is opened, it is another timer. It is not running.

| Function | What it does |
|----------|--------------|
| `open()` | Always works, for reading, for writing or both |
| `read()` | Waits until the timer expires, also if it is not running. Returns 8 bytes: how many times it has expired since the last read, or since it was set |
| `read()` with `O_NONBLOCK` | If the timer has not expired, fails with `EAGAIN` |
| `write()` | [Chooses the clock](#choose-the-clock) or [sets the timer](#set-the-timer). It never waits |
| `poll()` | It can be read if the timer has expired. As on Linux, it can never be written, although `write()` always works |
| `fstat()` | A character device, with the [state of the timer](#get-the-time-that-is-left) |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `ftruncate()` | Fails with `EINVAL` |
| `close()` | Ends the timer |

## Format

All the numbers are little-endian, as in the memory of a container. The times are in nanoseconds, with 8 bytes and a sign. The largest one, about 292 years, means never.

### Choose the clock

Write 4 bytes, with the number of the clock:

| Number | Clock |
|--------|-------|
| 0 | `CLOCK_REALTIME` |
| 1 | `CLOCK_MONOTONIC`. This is the one of a file that was just opened |

This also stops the timer. The clock only matters for absolute times.

### Set the timer

Write 40 bytes, in a single `write()`:

| Offset | Size | What it is |
|--------|------|------------|
| 0  | 4 | 1 if the first time is an absolute one, as with `TFD_TIMER_ABSTIME`. Otherwise 0 |
| 4  | 4 | 0 |
| 8  | 8 | When it expires for the first time: from now on, or what the clock then shows. 0 stops the timer |
| 16 | 8 | The time between the next ones, or 0 if it only expires once |
| 24 | 8 | What `CLOCK_REALTIME` shows now in the container |
| 32 | 8 | What `CLOCK_MONOTONIC` shows now in the container |

- The last two are only used for an absolute time, and only the one of the clock that was chosen. They are needed because the clocks of a container are not always the ones of the system. For example, [on Zephyr](../../WritingContainers.md#differences-on-zephyr) they do not show the date.
- An absolute time can be in the past. Then the timer has already expired, also once for each interval since then.
- An absolute time of `CLOCK_REALTIME` is a date. If somebody changes the date of the system, the timer still expires at the date that was given. It can take a second until it notices the change.
- The new times replace the ones before, also what has expired and was not read yet.

### Get the time that is left

`fstat()` returns it, because a `read()` would take it away from who waits for the timer:

| Field | What it is |
|-------|------------|
| `st_mtim` | How long it takes until the timer expires the next time. 0 if it is not running, or if it only expires once and this has already happened |
| `st_size` | The time between two of them, in nanoseconds, or 0 |

`stat()` with the path does not know which timer is meant, so there both are 0.

## Errors

| Function  | Error    | Reason |
|-----------|----------|--------|
| `read()`  | `EINVAL` | The buffer has less than 8 bytes |
| `read()`  | `EAGAIN` | Only with `O_NONBLOCK` |
| `write()` | `EINVAL` | It is not one of the two formats, a time is negative, or there is no such clock. The timer does not change |

## Differences from Linux

- There is no `TFD_TIMER_CANCEL_ON_SET`, which makes a read fail when somebody changes the date. It is an error, as in Linux before 3.0.
- The only clocks are `CLOCK_REALTIME` and `CLOCK_MONOTONIC`.
- The timer can be late, for example if the system is busy, but it is never early. The next times do not move because of this. On Zephyr, the precision is the one of the system clock, `CONFIG_SYS_CLOCK_TICKS_PER_SEC`.

## Example

This program does not need the library. The timer expires each half second, but the program is slower, and is told how many times it was. Save it as `late.c`:

<!-- file: late.c -->

```c
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#define MS INT64_C(1000000)

int main(void)
{
	int timer = open("/dev/timerfd", O_RDWR);

	/* From now on. The first time, and the time between the next ones. The clocks are not needed. */

	const int64_t times[] = {0, 250 * MS, 500 * MS, 0, 0};
	uint64_t count;

	if (timer < 0 || write(timer, times, sizeof(times)) < 0) {
		perror("/dev/timerfd");
		return 1;
	}

	for (int i = 0; i < 2; i++) {
		usleep(1000000);

		if (read(timer, &count, sizeof(count)) < 0) {
			perror("/dev/timerfd");
			return 1;
		}

		printf("It expired %d times\n", (int)count);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o late.wasm late.c
```

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/timerfd=timerfd late.wasm
```

```
It expired 2 times
It expired 2 times
```
