<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# packets

A connection to one other program, where each read gives exactly one packet. This page is for anyone who writes a container that needs it, or a driver that serves it.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.values="/dev/values=packets"
```

It is its own protocol, and not a word of [`connection`](connection.md). A program that reads bytes would lose the rest of a packet without an error, and a program that reads packets would not find their ends.

It has no words. The program can always read and write.

## Which drivers fit

- [`stream`](../drivers/stream.md) with `packet`, without `server`
- [`pipe`](../drivers/pipe.md) with `packet`, without `ro` and `wo`

Both sides need the option `packet`. Otherwise, `open()` fails with `EPROTOTYPE`.

## What the program can rely on

It is the same as for a [`connection`](connection.md#what-the-program-can-rely-on), with these differences:

| Function | What it does |
|---|---|
| `write()` | Sends one packet, of 1 to 1024 bytes. It is sent completely or not at all |
| `read()` | Returns exactly one packet. Returns 0 at the end |
| `shutdown()` with `SHUT_WR` | Always possible. The other side reads the rest and then the end, and can still answer |

| Error | Reason |
|---|---|
| `EMSGSIZE` for `write()` | The packet has more than 1024 bytes |
| `EMSGSIZE` for `read()` | The buffer is too small. The packet is still there, and the next read gets it |

So a buffer of 1024 bytes is large enough. On NuttX and Zephyr, this limit is an [option of the build](../drivers/stream.md#differences-between-the-systems), and 1024 is its default. If a firmware has another value, this is the largest packet there.

The differences [between `stream` and `pipe`](connection.md#what-is-different-with-each-driver) are the same as for a connection.
