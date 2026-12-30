<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# timer

A file that can be read each time that a timer expires. The commands and the answers are text. This page is for anyone who writes a container that needs a timer, or a driver that serves one.

**Experimental:** the format can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.tick="/dev/tick=timer"
```

It has no words. The driver is [`timer`](../drivers/timer.md). It reaches nothing outside of the container, so Ocre [mounts it by itself](../../../containers/ImageFormat.md#automatic-mounts) if the user gives nothing for this path.

## The program starts the timer

The timer of an automatic mount has no options, so **it does not run** until the program starts it:

```c
int tick = open("/dev/tick", O_RDWR);

write(tick, "every 1000", 10);
```

Without this, the first `read()` returns the end of the file.

Some programs only read, so that the user can choose the time with an option such as `every=1000`. **Do not add a need for such a file.** With the need, the container would be created without the option, and the program would end at once. Say it in the description of the image instead.

A program that starts the timer itself works in both cases: its command replaces the options of the user.

## What the program can rely on

These sections of the page of the driver are the specification of this protocol: [Functions](../drivers/timer.md#functions), [Commands](../drivers/timer.md#commands) and the [errors](../drivers/timer.md#errors). In short:

- A `write()` is a command: `every TIME`, `every TIME after TIME`, `once TIME` or `stop`.
- A `read()` waits until the timer expires, and returns a line with how many times this happened since the last read.
- `poll()` works together with other files.
- The timer can be late, but it is never early.

Each `open()` is another timer. The binary form for programs of Linux is [another protocol](timerfd.md), because one cannot replace the other.
