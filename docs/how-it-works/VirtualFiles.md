<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Virtual files (VFS)

This page explains how virtual files work inside of Ocre, for developers who change it. To use them, check [Using virtual files](../using/vfs/README.md). To add a driver to your own application, check [Writing a VFS driver](../building/application/WritingDrivers.md).

## The parts

```mermaid
flowchart LR
    program[Program in the container] -->|WASI| wasi[wasi_vfs.c]
    wasi -->|virtual files| core[vfs.c]
    wasi -->|everything else| engine[Runtime engine]
    core --> drivers[Drivers]
    drivers -->|watch| watch[watch.c]
    drivers -.->|notify| core
    watch -.->|notify| core
```

The solid arrows are calls that do the work. The dotted ones only tell the core that something has changed, so that it asks the driver again.

| Part | File | What it does |
|------|------|--------------|
| WASI functions | `src/runtime/wamr-wasip1/wasi_vfs.c` | Replace the ones of the runtime engine for files. They know the file descriptors of the container and its memory |
| Core | `src/vfs/vfs.c` | Parses the options, finds the driver for a path, waits, and counts who uses a file. It knows nothing about WebAssembly |
| Watch | `src/vfs/watch.c` | One thread for all the containers, which waits for the sockets and devices that the drivers use. It only exists while there is something to wait for |
| Drivers | `src/vfs/drivers`, and what depends on the system in `src/platform` | [The interface](../building/application/WritingDrivers.md#the-interface) is in `<ocre/vfs.h>` |

The interface between the core and the WASI functions is `src/vfs/vfs_container.h`. It is not public: another [runtime engine](../building/application/CustomRuntime.md) cannot use the drivers.

## The WASI functions

When the runtime engine starts, `ocre_wasi_vfs_init()` looks for its functions for files, keeps their addresses, and registers other functions with the same names. The ones registered last are found first. The runtime engine itself is not changed.

Each new function first asks if the container has virtual files. If not, it calls the original one directly. This is also so if it [only has directories](../using/vfs/drivers/bind.md#only-directories) that it can write: then `wamr.c` gives them to the runtime engine, and there is no core. Otherwise, it finds out what the file descriptor or the path is:

| It is | What happens |
|-------|--------------|
| A virtual file | The core and the driver do it |
| A directory that leads to a virtual file | It is made up, together with the one of the host if there is one |
| Anything else | The original function does it |

- **File descriptors.** The ones of virtual files start at 2^20, because the runtime engine only uses low numbers.
- **Paths.** WASI has no absolute paths. A program opens a path relative to a directory that it already has. So for each directory that is open, there is its absolute path in the container. If the container has no directory `/`, it gets a virtual one.
- **Directories of the host,** from [`bind`](../using/vfs/drivers/bind.md), are given to the runtime engine. This includes the mounts of `-v` and the root directory of `filesystem`, which Ocre translates to `bind` before the runtime engine gets them. For `ro`, the rights to change something are taken away from the directory in the runtime engine. Everything that is opened from it inherits this. The checks in `wasi_vfs.c` only give better errors.
- **Functions that run early.** A module can have functions that run while the runtime engine creates the instance, before Ocre gets it. So the first WASI function that is called prepares the virtual files, if this was not done yet. The instance of a new thread also has such functions. There, the container has no files yet, also not usual ones, and the functions of the runtime engine return an error.
- **Memory.** All the pointers are checked before a driver gets them. Several buffers of `readv()` or `writev()` are put together in one, of up to 64 KB and 64 bytes, so that each call of the container is one call of the driver. The 64 bytes are for the address of the largest datagram. A datagram that does not fit is refused, and never cut.

## Protocols and needs

An image [says](../containers/ImageFormat.md#needs) which protocol it needs at a path. This is checked when the container is created:

1. `create()` of the context reads the needs from the image. They are compared with the devices, the mounts, the capabilities and the environment. A mount and `filesystem` are already devices with the driver `bind` at this point.
2. For each need without a device, the core looks for the first driver that serves the protocol and has the flag `OCRE_VFS_REACHES_NOTHING`. If there is one, it is added to the devices of the container.
3. The runtime engine creates the container, and mounts everything. After `mount()`, the core asks each driver with [`protocol()`](../building/application/WritingDrivers.md#say-which-protocol-it-serves) what it serves with these options, and compares it with the need.

Only the core knows the rules, in one function for all the protocols. It knows two drivers by their name, `bind` and `null`, because they only give a [warning](../containers/ImageFormat.md#when-a-protocol-fits).

If a need is not given, the message lists the drivers that fit. For this, the core uses the list `protocols` of each driver, without mounting anything. The options in the example, such as `dst=HOST,port=PORT`, come from a small table for the drivers of Ocre.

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
- **Stop:** `ocre_vfs_wake()` wakes up the threads. The one that has to run the [handler](../containers/WritingContainers.md#stop) notices it, runs it, and its function fails with `EINTR`. The other threads continue to wait.

## Locks

Each container has these. They are always taken in this order:

1. `wasi->lock`: the table of file descriptors. It is never held while something waits, or while a function of a driver runs.
2. `driver_lock`: held while a function of a driver runs, but never while it waits.
3. The locks of the drivers.
4. `lock` of `watch.c`, and then `lock` of `vfs.c`: the generation, and the number of users of each file.

A file has a counter of its users. A function that is using it keeps it alive, also if another thread closes it. The driver is told with `close()` when nobody uses it anymore.

## The files of an image

The driver `image`, in `src/vfs/drivers/image.c`, serves the [files of an image](../containers/ImageFormat.md#files-of-an-image) from its layers. It cannot be chosen with `-D`: Ocre mounts it by itself, once for each entry at the top of the image.

- When the container is created, and again when it is loaded or started in its own process, `src/ocre/container_files.c` reads the headers of all the layers. It makes a table with the path, the layer, the position and the size of each file. A later layer replaces the entries of the ones before. If the image only has its program, `others` in its [`info`](StateInformation.md#images) is 0, and nothing is read or mounted.
- The driver has the flag `OCRE_VFS_READ_ONLY`, so everything that would change something fails with `EROFS`.
- `read()` reads from the position in the tar file. So nothing is stored twice, and littlefs and FAT do not limit the names: `A` and `a` are two files.
- A symbolic link is followed in the table. So it cannot lead out of the image, and `..` stops at the top.
- A [volume](../containers/ImageFormat.md#volumes) gets its copy from the same table. The copy is made in a directory of `volumes` with the name `.ID`, where `ID` is the container. When it is complete, it gets the name of the volume, but only if nobody else has created it in the meantime. So a container never sees a part of the files. If the volume was already there, but empty, the files are moved into it one after the other.
- For a read-only mount of an empty volume, nothing is copied. The driver serves the directory of the image in its place.
- A path in the image cannot have `..`, so a copy never leaves its directory. Links are copied as the files to which they lead, and links that lead around in a circle end at the limit for the number of files.
- With `-k filesystem`, the copy is in the root directory of the container. If the image has other files around the volume, as in `/var/lib/app`, the directory is mounted again on top of them.

## Between containers

Some drivers connect containers, such as [`messages`](../using/vfs/drivers/messages.md), [`stream`](../using/vfs/drivers/stream.md) and [`pipe`](../using/vfs/drivers/pipe.md). For this, containers meet on a *bus*, which is a group of names. The option `bus` chooses it, and only containers of the same context can be on the same one. This part does not depend on what they send.

| Part | File | What it does |
|------|------|--------------|
| Bus | `src/vfs/drivers/bus.c` | The option `bus`, and which names are valid |
| Directory of a bus | `src/platform/posix/vfs/bus_directory.c` | Only on Linux: who is on the bus, in all the processes |
| Drivers | `src/vfs/drivers/messages.c`, `stream.c` | The options, the paths and the errors. `stream.c` is also the driver `pipe` |
| Messages, for Linux | `src/platform/posix/vfs/messages.c` | How a message gets to the others, and the queues |
| Messages, for NuttX and Zephyr | `src/vfs/drivers/messages_memory.c` | The same functions as the one for Linux, which are in `messages.h` |
| Connections, for Linux | `src/platform/posix/vfs/stream.c` | Unix sockets for `stream`, and named pipes for `pipe` |
| Connections, for NuttX and Zephyr | `src/vfs/drivers/stream_memory.c` | The same functions as the one for Linux, which are in `stream.h` |

The driver gets the working directory of the context in `mount()`, [from the runtime engine](../building/application/CustomRuntime.md#the-context). Together with the option `bus`, it is the text `WORKDIR/buses/BUS`. Two mounts are on the same bus if this text is the same.

### In one process

On NuttX and Zephyr, all the containers are in one process. The text is only a name. Each driver has one list in memory with everybody who is on any bus, and one mutex for it.

- **`messages`:** a message is there once, and counts how many readers still need it. Whoever sends calls `ocre_vfs_notify()` for each reader.
- **`stream`:** the list has the servers, and the clients that wait because a queue is full. A connection is not in it. It is one block of memory with two ring buffers, and the last side that closes it frees it. Each side calls `ocre_vfs_notify()` for the other one when there is data or room, or when a direction ends.
- **`pipe`:** this is the same block of memory, but the first side creates it, and the second one comes later. The sides are in the list too, to find a pipe that waits for its second side.

The unit tests also run these versions on Linux, with the same tests.

### In several processes

On Linux, each container can be in its own process, and there is no process that knows all of them. The text is a directory. Each member is a pipe with a name (FIFO) there:

```
buses/default/temperature,r0123456789abcdef
              NAME        |ID
                          ROLE
```

The role is a letter that says what it is for the driver. The file is locked for as long as it is open. If a process crashes, the kernel removes the lock. Who finds a file without a lock deletes it. No ID is used twice, so this can never delete the file of a new member.

For `messages`, each open file is a member. The role is `r` for a reader of a topic, `w` for a file that is only open for writing, and `a` for a reader of `.all`, which has no name. To send a message, a container looks through the directory, and writes to the pipes of the readers. There is nothing in between.

- **Several processes, one pipe.** All that is written to a pipe has the same size, less than `PIPE_BUF`. The kernel never mixes or splits this, so many can write to one pipe, and also read from it.
- **Full queues.** So if a queue is full, who sends removes the oldest message by itself. It does not matter if the reader is slow, or even stopped. With a socket this would not work, because only its owner can read from it.
- **Lost messages.** Who removes a message writes the number into its own record, together with the number of the removed one. Before a reader returns a message, it takes everything out of its pipe into a queue in its memory. So it knows all these numbers.
- **Waiting.** A reader uses `ocre_vfs_watch()` for its pipe.

For `stream`, only a server is a member, with the role `s`. Its pipe is not used for data. Next to it, there is a socket with the same ID, where it listens:

```
buses/default/database,sfedcba9876543210
buses/default/.fedcba9876543210
```

- **Finding the server.** A client looks for a member with this role and name, and connects to its socket. After this, the kernel does everything, also if one of the two processes crashes. With `packet`, the type of the socket is `SOCK_SEQPACKET`.
- **Only one server.** A server first becomes a member, and then looks for others with its name. So if two start at the same time, at least one of them finds the other one.
- **Long paths.** The address of a socket can only have 107 characters. So the path begins with `/proc/self/fd/N`, where N is the open directory of the bus.
- **Full queue.** The kernel does not tell a client when there is room again. So it tries again after 10 ms, and each time it waits twice as long, up to one second. The core wakes up that often in any case.
- **`ECONNRESET`.** If the other side did not read everything, the kernel tells this once: after the data that is left, but with packets before it. The driver keeps it until the end, so that it is the same everywhere.

For `pipe`, a socket is not enough. The first side writes before the second one is there, and a socket cannot keep this. So these are two FIFOs, one for each direction. The first side is a member with the role `p`, or `k` with `packet`, and creates them next to its file:

```
buses/default/link,p0011223344556677
buses/default/.0011223344556677
buses/default/.0011223344556677.back
```

- **Keeping the data.** The kernel keeps the data of a FIFO while somebody has it open. So the first side also opens the end for reading of the FIFO that it writes to. When the second side is there, it closes this end. From then on, it gets `EPIPE` if the second side leaves.
- **Who is there.** The first side has the lock of a member. The second one has another type of lock (`F_OFD_SETLK`) on the same file, and sets a permission bit of it as a mark. The mark stays if the second side crashes. So a pipe with the mark and without both locks is an old one, and nobody joins it anymore.
- **Both at the same time.** The two sides have to find each other, and not create two pipes. So whoever opens a pipe has a lock on the directory of the bus while it looks for the other side. This only takes a moment. If somebody else has the lock, `open()` tries again, as with the full queue of `stream`. A container that is paused in this moment keeps the others waiting until it continues or ends.
- **The end.** A FIFO only tells that nobody writes to it anymore if there was somebody since it was opened for reading. So the second side opens each direction for writing once, also if it never writes.
- **Packets.** The size and the packet are written together, and are smaller than `PIPE_BUF`. So the kernel never splits them.
- **Waiting.** `ocre_vfs_watch()` can only watch one descriptor for each file. If a pipe waits for both FIFOs, this is an `epoll` descriptor with both of them.

## The network

`src/vfs/drivers/net.c` has the drivers [`tcp_client`](../using/vfs/drivers/tcp_client.md), [`tcp_server`](../using/vfs/drivers/tcp_server.md) and [`net`](../using/vfs/drivers/net.md). They only have different options and paths, and serve the protocols `connection`, `server` and `network`. What an open file is, such as a connection, a server or a text, follows from its path.

- **Names.** `getaddrinfo()` waits, and it cannot be interrupted. So threads call it. There are up to `CONFIG_OCRE_VFS_NET_LOOKUPS` for each mount, and they only exist while there are names to look up. If they are slow and the container closes the files, they go on alone, and the last one frees the mount if the container is removed. All the files that wait for the same name get its answer, so no two threads look for the same one.
- **Addresses.** If a name has several, the driver tries one after the other, without waiting for any of them.
- **Servers.** The driver first tries a socket for IPv6 that also accepts IPv4. If the system does not have this, it uses one for IPv4, or at last one only for IPv6. With `SO_REUSEADDR`, connections that have ended do not keep the port. Two servers are still not possible.
- **Texts.** The files in `dns` and `sockets` have a text, which is made once. So a program that reads it in small parts does not get a mixture of two states.
- **The number of a socket.** A driver can give a number to an open file, in `id` of `struct ocre_vfs_stat`. The container finds it with `fstat()`. The driver `net` uses it as the name in `sockets`. Without it, Ocre makes a number from the path.
- **The other side.** The driver keeps the address that `accept()` or `connect()` gave, and does not ask with `getpeername()`, because this fails after the other side has ended the connection.
- **Datagrams.** Each call of the driver is one datagram. For `udp-listen`, the driver reads the datagram behind the room for the longest address, writes the address, and moves the data to it. So it needs no second buffer. A socket for UDP does not have `SO_REUSEADDR`, because on Linux two containers could then have the same port.
- **`TCP_NODELAY`.** It is always enabled, because a container has no way to ask for it, and without it the second of two small writes waits for the other side.
- **One interface.** `ocre_platform_bind_to_interface()` is different on each system. The driver tries it in `mount()`, so that the container is not created if the system cannot do it.
- **Waiting.** This is `ocre_vfs_watch()`. There is one exception: the simulator of Zephyr with the sockets of the computer (`CONFIG_NET_NATIVE_OFFLOADED_SOCKETS`) has no thread for it, because it ends if two threads wait for the same socket. There, a container looks for data every 20 ms.
- **The capability `networking`** adds the device `/net=net` in `instance_create()` of `src/runtime/wamr-wasip1/wamr.c`.

## The hardware

The drivers `gpio` and `mmio` give each pin and each register to only one container, from when it is created until it is removed.

On NuttX and Zephyr, and with the Ocre Library on Linux, `mount()` is enough for this: all the containers are in one process, and their mounts are there until they are removed.

With the programs of Linux, each container that runs has its own process. There, the kernel prevents that two of them have the same thing:

- **`gpio`:** a line that somebody has requested cannot be requested again (`EBUSY`).
- **`mmio`:** the kernel does not check this. So each process locks the bytes of `/dev/mem` or of the UIO device that have the addresses of its registers (`F_OFD_SETLK`). This is only for Ocre, and does not stop other programs. The lock belongs to the file in `/dev`, and not to the device. So it does not work between the computer and an OCI container, which has its own file for the same device.

If a process crashes, the kernel gives everything back.

### A container that does not run

A container that is stopped has no process, so nothing holds its pin. Only its [settings](StateInformation.md#settings-of-a-container) are there. So whoever creates a container compares its devices with the settings of all the others, in `create_container()` of `src/programs/common/local.c`. There is no other list, so nothing has to be cleaned up when a container is removed, or after a crash.

- **The driver compares,** with its function `conflict()`. Only `gpio` knows that `name=GPIO17` and `port=gpiochip0,pin=17` can be the same pin. It looks for both at this moment, because the kernel can change the numbers. `ocre_vfs_conflict()` calls it, and the programs do not know the options.
- **What cannot be found is not compared,** for example the pin of a USB adapter that is not there. Otherwise, one old container would prevent all the new ones. If the adapter comes back, the kernel decides which container gets the pin.
- **Two at the same time.** Whoever creates a container has a shared lock on the directory of the containers. With one of these drivers, it is an exclusive one, until the settings are saved. Otherwise, two of them would not find each other. So the others that create a container wait for this, as they do while an image is removed.
- **Only one working directory.** Nobody knows the settings in another one, so there the kernel decides when the container starts.

## Add a driver to Ocre

1. Write it in `src/vfs/drivers`. What is different for each system goes behind an interface in `src/platform/include/ocre/platform`, as for `gpio`. Follow the [rules](../building/application/WritingDrivers.md#the-rules).
2. Add it to `src/vfs/drivers.h`, and to the list `builtin_drivers` in `src/vfs/vfs.c`. Also add it to `src/vfs/CMakeLists.txt` for Linux and Zephyr, and to `nuttx/ocre/Makefile` for NuttX.
3. Add its option `CONFIG_OCRE_VFS_...` for each system where it works: `src/platform/posix/include/ocre/platform/config.h` for Linux, or `src/vfs/CMakeLists.txt` if only Linux has it, `nuttx/ocre/Kconfig` for NuttX, and `zephyr/Kconfig` for Zephyr.
4. If it serves a [protocol](../using/vfs/protocols/README.md) that exists, add it to the page of the protocol. For a new one, write a page in `docs/using/vfs/protocols`: it is a promise to all the images that use it.
5. Write the page of the driver in `docs/using/vfs/drivers`, with the same parts as the others, and add it to the [list of drivers](../using/vfs/README.md#the-drivers) and to `docs/README.md`. If the list says that it works on Linux, the page is also a manual page of the packages.
6. Add its tests: `tests/unit/vfs` for what is hard to cause, `tests/system/vfs.c` for what the container sees, and `tests/system/cli/test_cli.py` for the options. The examples of its page are [tested automatically](../contributing/tests/SystemTests.md#examples-of-the-documentation). Each protocol has one test program, which runs with every driver that serves it.
