<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# How virtual files work

This page is for developers who change Ocre. Who only writes a driver needs [this one](WritingDrivers.md).

## The parts

```mermaid
flowchart LR
    program[Program in the container] -->|WASI| wasi[wasi_vfs.c]
    wasi -->|virtual files| core[vfs.c]
    wasi -->|everything else| engine[Runtime engine]
    core --> drivers[Drivers]
    drivers -.->|notify| core
    drivers <--> watch[watch.c]
```

| Part | File | What it does |
|------|------|--------------|
| WASI functions | `src/runtime/wamr-wasip1/wasi_vfs.c` | Replace the ones of the runtime engine for files. They know the file descriptors of the container and its memory |
| Core | `src/vfs/vfs.c` | Parses the options, finds the driver for a path, waits, and counts who uses a file. It knows nothing about WebAssembly |
| Watch | `src/vfs/watch.c` | One thread for all the containers, which waits for the sockets and devices that the drivers use. It only exists while there is something to wait for |
| Drivers | `src/vfs/drivers`, `src/platform/zephyr/vfs` | [The interface](WritingDrivers.md#the-interface) is in `<ocre/vfs.h>` |

The interface between the core and a runtime engine is `<ocre/vfs_container.h>`. Another [runtime engine](../CustomRuntime.md) can use it too.

## The WASI functions

When the runtime engine starts, `ocre_wasi_vfs_init()` looks for its functions for files, keeps their addresses, and registers other functions with the same names. The ones registered last are found first. The runtime engine itself is not changed.

Each new function first asks if the container has virtual files. If not, it calls the original one directly. Otherwise, it finds out what the file descriptor or the path is:

| It is | What happens |
|-------|--------------|
| A virtual file | The core and the driver do it |
| A directory that leads to a virtual file | It is made up, together with the one of the host if there is one |
| Anything else | The original function does it |

- **File descriptors.** The ones of virtual files start at 2^20, because the runtime engine only uses low numbers.
- **Paths.** WASI has no absolute paths. A program opens a path relative to a directory that it already has. So for each directory that is open, there is its absolute path in the container. If the container has no directory `/`, it gets a virtual one.
- **Directories of the host,** from [`bind`](drivers/bind.md), are given to the runtime engine, as the mounts of `-v` are. For `ro`, the rights to change something are taken away from the directory in the runtime engine. Everything that is opened from it inherits this. The checks in `wasi_vfs.c` only give better errors.
- **Functions that run early.** A module can have functions that run while the runtime engine creates the instance, before Ocre gets it. So the first WASI function that is called prepares the virtual files, if this was not done yet. The instance of a new thread also has such functions. There, the container has no files yet, also not usual ones, and the functions of the runtime engine return an error.
- **Memory.** All the pointers are checked before a driver gets them. Several buffers of `readv()` or `writev()` are put together in one, of up to 64 KB, so that each call of the container is one call of the driver.

## Waiting

The core has a counter for each container, the *generation*. Everything that could end a wait increments it, and wakes up all the threads that wait: `ocre_vfs_notify()`, the end of the container, a signal, and a file that is closed.

```mermaid
sequenceDiagram
    participant P as Program
    participant C as Core
    participant D as Driver
    P->>C: read()
    C->>C: remember the generation
    C->>D: read()
    D-->>C: -EAGAIN
    C->>D: poll()
    D-->>C: nothing yet, and a time limit
    Note over C: Wait until the generation changes, or for the time limit
    D->>C: ocre_vfs_notify()
    C->>D: read()
    D-->>C: data
    C-->>P: data
```

Because the generation is read before the driver is called, a change in between is never lost.

If a program waits in `poll()` for virtual files and for others, one thread has to wait for both. The others can only be waited for in the runtime engine. So there is an event of the system in the table of its file descriptors, which the container cannot see. The core raises it when the generation changes. This is the *waker*.

A driver that says that it is ready, but then returns `-EAGAIN`, is asked again after 1 ms. In any case, a thread looks again after one second.

## Kill and stop

- **Kill, exit, or an error:** `ocre_vfs_interrupt()` makes everything that waits fail with `EINTR`. The runtime engine then ends the threads. When the instance is destroyed, all its files are closed.
- **Stop:** `ocre_vfs_wake()` wakes up the threads. The one that has to run the [handler](../WritingContainers.md#stop) notices it, runs it, and its function fails with `EINTR`. The other threads continue to wait.

## Locks

Each container has these. They are always taken in this order:

1. `wasi->lock`: the table of file descriptors. It is never held while something waits, or while a function of a driver runs, except `close()`.
2. `driver_lock`: held while a function of a driver runs, but never while it waits.
3. The locks of the drivers.
4. `lock` of `watch.c`, and then `lock` of `vfs.c`: the generation, and the number of users of each file.

A file has a counter of its users. A function that is using it keeps it alive, also if another thread closes it. The driver is told with `close()` when nobody uses it anymore.

## Add a driver to Ocre

1. Write it in `src/vfs/drivers` if it is for all the systems, or in `src/platform/zephyr/vfs` if it is only for Zephyr. Follow the [rules](WritingDrivers.md#the-rules).
2. Add it to `src/vfs/CMakeLists.txt`, `src/vfs/drivers.h`, and the list `builtin_drivers` in `src/vfs/vfs.c`.
3. Add its option `CONFIG_OCRE_VFS_...` to `zephyr/Kconfig`, and to `src/platform/posix/include/ocre/platform/config.h` if it also works on Linux.
4. Write its page in `docs/vfs/drivers`, with the same parts as the others, and add it to the [list of drivers](README.md#the-drivers) and to `docs/README.md`.
5. Add its tests: `tests/unit/vfs` for what is hard to cause, `tests/system/vfs.c` for what the container sees, and `tests/system/cli/test_cli.py` for the options. The examples of its page are [tested automatically](../tests/SystemTests.md#examples-of-the-documentation).
