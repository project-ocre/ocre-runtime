<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# connection

A stream of bytes to one other program, in both directions. This page is for anyone who writes a container that needs a connection, or a driver that serves one. It says what works with every driver.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.server="/dev/server=connection,about=Where to send the values"
```

## Words

| Word | The program |
|---|---|
| None | Reads and writes |
| `ro` | Only reads. It opens the file with `O_RDONLY` |
| `wo` | Only writes. It opens the file with `O_WRONLY` |
| `half-close` | Calls `shutdown()` with `SHUT_WR`, and then still reads the answer |

`ro` and `wo` cannot be used together. `half-close` is for both directions, so do not use it with one of them.

## Which drivers fit

| Driver | `connection` | `ro`, `wo` | `half-close` |
|---|---|---|---|
| [`tcp_client`](../drivers/tcp_client.md) | Yes | Yes | On Linux and NuttX. Zephyr cannot do it |
| [`stream`](../drivers/stream.md), without `server` and `packet` | Yes | Yes | Yes |
| [`pipe`](../drivers/pipe.md), without `packet` | Yes, without `ro` and `wo` | Yes. With the option `ro` or `wo`, only the same word fits | Yes, without `ro` and `wo` |

So a program that ends its request with `shutdown()` should have the word `half-close`. Then the user gets the error when the container is created, and not when the server does not answer. Better, use a format that says how long the request is, as HTTP does. This works everywhere.

## What the program can rely on

| Function | What it does |
|---|---|
| `open()` | Gives one connection. If this is not possible, it fails. Each `open()` is another connection |
| `read()`, `recv()` | Waits for data, and returns what there is: a part of what the other side wrote, or several writes together. Returns 0 at the end, when the other side has closed and everything was read |
| `write()`, `send()` | Sends the data, or a part of it. If the other side is slow, it waits. [Write in a loop](../drivers/stream.md#write-everything) |
| `read()`, `write()` with `O_NONBLOCK` | Fail with `EAGAIN` instead of waiting |
| `poll()` | Can be read if there is data, or at the end. Can be written if there is room. When the other side has closed, it can also say that the file can be written. Then `write()` can fail, for example with `EPIPE` |
| `shutdown()` with `SHUT_WR` | Only with `half-close`: the other side reads the rest and then the end. It can still answer |
| `close()` | Ends the connection. It does not wait. [Read everything first](../drivers/tcp_client.md#limits), otherwise the other side can lose the end of what you wrote |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |

| Error | Reason |
|---|---|
| `EPIPE` for `write()` | The other side has closed. There is no signal `SIGPIPE` |
| `ECONNRESET` | The connection ended in a way that is not normal. Not all the drivers notice this |
| `EMFILE` for `open()` | There are too many files or connections |

`EAGAIN` only means that there is nothing now, so wait with `poll()`, and try again. Another error of `open()` or `read()` means that the connection does not work. Close the file, wait, and open it again.

## What is different with each driver

A program that works with every driver must be ready for all of this:

| | `tcp_client` | `stream` | `pipe` |
|---|---|---|---|
| Nobody is on the other side | `open()` fails, for example with `ECONNREFUSED` or `EHOSTUNREACH` | `open()` fails with `ECONNREFUSED` | `open()` works. The first `read()` waits until somebody opens the other side |
| A second connection at the same time | Possible | Possible | `open()` fails with `EBUSY` if two containers have it |
| The other side ends before it has read everything | `ECONNRESET`, or nothing | `ECONNRESET` once | Nothing. It never gives `ECONNRESET` |
| Data that can wait | Some KB or more | On NuttX and Zephyr, 1 KB for each direction by default | The same as `stream` |

**Do not write more than 1 KB before you read,** if the other side does the same. On NuttX and Zephyr, both would wait forever. A firmware can also have [less](../drivers/stream.md#differences-between-the-systems) than 1 KB. A program that reads while it writes, with `poll()`, always works.

A successful `write()` does not mean that the other program has read the data. If this is important, the other side has to answer.
