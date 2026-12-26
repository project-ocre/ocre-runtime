<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Architecture

This page explains how the parts of Ocre work together while containers run, on a microcontroller and on Linux. What is inside of the Ocre Library, and the life of a container in it, is in its [design](Design.md).

## The idea

An **image** is a WebAssembly file. A **container** is an image with its settings, such as its arguments and what it can access. A **runtime engine** executes it. All of this is in the **Ocre Library**, which is the same everywhere:

```mermaid
flowchart TB
    subgraph containers [Containers]
        a[Container] ~~~ b[Container] ~~~ c[Container]
    end
    containers -- WASI --> engine[Runtime engine]
    engine --- library[Ocre Library]
    library --> platform[Ocre Platform]
    platform --> zephyr[Zephyr] & nuttx[NuttX] & linux[Linux]
```

A container only knows [WASI](https://wasi.dev), a small standard interface for files, clocks, random numbers and sockets. It does not know on which operating system it runs, so the same image works on all of them.

The library does not run by itself. There is always a program around it:

| Program | Where the containers run | Who controls them |
|---------|--------------------------|-------------------|
| [`firmware` sample](samples/firmware.md) on Zephyr | One thread for each container, all in the firmware | The `ocre` command, in the shells of Zephyr |
| [`ocred`](programs/nuttx.md) on NuttX | One thread for each container, all in `ocred` | The `ocre` command, in the shells of NuttX |
| [Daemon](programs/daemon.md) on Linux | One process for each container | `ocre`, through the `ocred` daemon |
| [Daemonless](programs/daemonless.md) on Linux | One process for each container | `ocre` itself |
| [Your application](EmbeddingOcre.md), on all of them | One thread for each container, all in your process | Your code |

All but the last one have the same command line, [`ocre`](cli/commands.md). It uses the same code, and the same [end-to-end tests](tests/SystemTests.md#end-to-end-tests) check all of them.

## What is behind a file

A program in a container opens files with its C library, as any other program. Ocre decides what is behind each path when the container is created:

```mermaid
flowchart LR
    program[Program in the container] -- WASI --> ocre{Which path?}
    ocre --> own[Its own directory]
    ocre --> mount[A directory or a volume of the host]
    ocre --> driver[A driver of Ocre]
```

- **Its own directory**, with the `filesystem` [capability](WritingContainers.md#capabilities).
- **A mount:** a [directory or volume](WritingContainers.md#files), which other containers can use too. The driver [`bind`](vfs/drivers/bind.md) also does this for a single file or a device, and can make it read-only.
- **A [virtual file](vfs/README.md):** there is no file in a file system. A *driver*, which is a part of Ocre or of your application, answers each `open()`, `read()`, `write()` and `poll()`.

So virtual files are how a container gets something that WASI does not have. It does not need functions of Ocre, and does not know what is behind the path. The same image can get something else there on another device. This works in the same way on a microcontroller and on Linux, where the driver runs in the process of the container.

## On a microcontroller

There is one program, the firmware. It has the drivers, Zephyr, the Ocre Library, and usually the shell:

```mermaid
flowchart LR
    subgraph firmware [Firmware]
        direction LR
        console[Shell on the console] & telnet[Shell on telnet] --> cmd[ocre command]
        cmd --> context[Context]
        context --> c1[Container, a thread] & c2[Container, a thread]
        c1 & c2 --> log[Logs in RAM]
    end
    storage[(Flash, with a file system)] --- context
```

- The images, the volumes and the files of the containers are in a file system in the flash. They are still there after a restart.
- The settings of the containers are there too, so the [firmware](samples/firmware.md#after-a-restart-of-the-device) has the same containers after a restart. They are only written when somebody creates, removes, starts or stops a container, and never when a container exits or starts again by itself, because this would wear out the flash. For your own application, this is an [option](CustomZephyrApplication.md#containers-after-a-restart).
- If a container has a [restart policy](cli/commands.md#container-create), it starts again by itself. There is no other thread that watches the containers.
- The [logs](cli/commands.md#container-logs) are only in RAM, because writing all the output to the flash would wear it out.
- All the shells share the same context. So a container that was started in the console can be stopped with telnet.
- `ocre stop`, `ocre kill` and `ocre pause` need the runtime engine, because there is no process that the system could end or suspend. There is [one type of container](WritingContainers.md#aot-images) for which they do not work.

With NuttX, it is almost the same. The difference is that [`ocred`](programs/nuttx.md) is a program that has to be started, and all the containers end with it. When it starts again, it has the same containers, as after a restart of the device.

If your product does not need a shell, leave it out, and call the library from your own code. Check [Custom Zephyr application](CustomZephyrApplication.md).

## On Linux

Each container has two processes:

- The **process of the container** has the runtime engine, and nothing else to do.
- Its **supervisor** is very small. It starts the other process, waits until it ends, writes the output to the log, and starts it again if there is a [restart policy](programs/daemonless.md#restart-policy).

```mermaid
flowchart LR
    ocre1[ocre] -- socket --> ocred
    ocred -- one for each request --> helper[Helper]
    helper --> dir
    helper -- socket --> s1
    subgraph dir [Working directory]
        images[(Images)]
        volumes[(Volumes)]
        files[(Settings, status and log of each container)]
    end
    s1[Supervisor] --> p1[Process of the container]
    s2[Supervisor] --> p2[Process of the container]
    s1 & s2 --- files
```

There is no other process that knows everything. What Ocre knows about a container is in the files of its directory, and in its supervisor while it runs. So if the daemon crashes, the containers keep running, and the next daemon controls them.

When the system shuts down, or when the daemon is stopped, the containers are [asked to end](programs/daemonless.md#signals-of-the-operating-system) first, so that they can save their data.

Without the daemon, `ocre` does the work of the helper by itself. This is the only difference between how the two programs run the containers. [Daemon or daemonless](Packages.md#daemon-or-daemonless) compares how they are used.

This is what happens in `ocre run`:

```mermaid
sequenceDiagram
    participant U as ocre
    participant H as Helper, or ocre itself
    participant S as Supervisor
    participant C as Process of the container
    U->>H: create
    H->>H: check the image, and save the settings
    U->>H: start
    H->>S: start the supervisor
    S->>C: start the process
    C->>C: load the image, and run it
    C-->>S: output
    S-->>U: output, also to the log
    C-->>S: exit code
    S->>S: save the exit status
    S-->>U: it has exited
```

### Why there are so many processes

- **A crash stays in one container.** A runtime engine is a large program that executes code from others. If it has an error, only the process of this container ends, and the supervisor still knows how.
- **`ocre kill` always works,** also if the runtime engine does not react anymore. The system ends its process.
- **The memory is free after a container ends,** because its process does not exist anymore.

It costs less than 1 MB of memory for each container, in addition to what the container itself needs. On a microcontroller there are no processes, so there the containers are threads.

## What separates a container from the rest

A container is not a virtual machine, and it is not like a container of Docker, which uses functions of the Linux kernel. What separates it from the rest is WebAssembly:

- It can only read and write its own memory. The runtime engine checks each access.
- It cannot call the operating system. It only has the functions of WASI, and Ocre decides what they give access to.
- It starts with nothing: no files, no network. Each [capability](WritingContainers.md#capabilities), mount and [virtual file](vfs/README.md) is given when it is created.

What this does not do:

- There is no limit for the time of the processor, or for the space in a volume. A container can make the others slow.
- An error in the runtime engine could allow a container to leave it. On Linux it would then have the permissions of the user that runs Ocre, and on a microcontroller, access to everything. So only run images from somebody that you trust, and keep Ocre up to date.

If you find a problem of this type, please [report it in private](../.github/SECURITY.md).
