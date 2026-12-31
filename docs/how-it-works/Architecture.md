<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Architecture

This page is for anyone who wants to understand Ocre before using or changing it. It explains how the parts work together while containers run, on a microcontroller with NuttX or Zephyr, and on Linux. [Design](Design.md) is about the inside of the Ocre Library, and the life of a container in it.

## The idea

An **image** is what a registry stores, in the [format of OCI](../containers/ImageFormat.md). It has the program, which is a WebAssembly file such as `app.wasm`, the other files that the program needs, and its default settings. A **container** is created from an image, with the choices of the user, such as its arguments and what it can access:

```mermaid
flowchart LR
    subgraph registry [Container registry]
        subgraph image [OCI image]
            direction TB
            wasm[app.wasm] ~~~ files[Other files] ~~~ settings[Settings]
        end
    end
    subgraph device [Device with Ocre]
        copy[(The same image)]
        subgraph c1 [Container]
            p1[app.wasm] ~~~ f1[Other files]
        end
        subgraph c2 [Another container]
            p2[app.wasm] ~~~ f2[Other files]
        end
        copy -- ocre create --> c1 & c2
    end
    image -- ocre pull --> copy
```

A **runtime engine** executes the program of a container. It is in the **Ocre Library**, which is the same everywhere:

```mermaid
flowchart TB
    subgraph containers [Containers]
        a[Container] ~~~ b[Container] ~~~ c[Container]
    end
    containers -- WASI --> library["<b>Ocre Library</b><br>with the runtime engine"]
    library --> linux[Linux] & nuttx[NuttX] & zephyr[Zephyr]
```

A container only knows [WASI](https://wasi.dev), a small standard interface for files, clocks, random numbers and sockets. It does not know on which operating system it runs, so the same image works on all of them.

The library does not run by itself. There is always a program around it, and there are four ways to do this, the **modes** of Ocre:

| Mode | What it is | Where |
|------|------------|-------|
| [Daemon](../using/modes/daemon.md) | The `ocred` program controls the containers, and the `ocre` command sends requests to it. Each running container has its own process | Linux |
| [Daemonless](../using/modes/daemonless.md) | There is no `ocred`. Each `ocre` command does the work itself, and each running container has its own process | Linux |
| [Monolithic](../using/modes/monolithic.md) | Everything is in one program. A server has the containers, which are threads, and the `ocre` command sends requests to it | NuttX, Zephyr |
| [Library](../using/modes/library.md) | There is no `ocre` command. Your own application calls the library | Linux, NuttX, Zephyr |

With the daemon and with daemonless, each container has its own process. In the other modes, it is a thread. [Monolithic](../using/modes/monolithic.md#differences-to-the-daemon) has a table with the differences to the daemon.

A *firmware* is the file that is flashed to a device. It has the monolithic mode, or your own application.

The [`ocre`](../using/cli/ocre.md) command is the same in the first three. It uses the same code, and the same [end-to-end tests](../contributing/tests/EndToEndTests.md) check all of them.

## What is behind a file

A program in a container opens files with its C library, as any other program. Ocre decides what is behind each path when the container is created:

```mermaid
flowchart LR
    program[Program in the container] -- WASI --> ocre{Which path?}
    ocre --> own[Its own directory]
    ocre --> mount[A directory, a file or a volume of the host]
    ocre --> driver[A virtual file, served by a driver]
```

- **Its own directory**, with the `filesystem` [capability](../containers/WritingContainers.md#capabilities).
- **A mount:** a [directory, a file or a volume](../containers/WritingContainers.md#files) of the host, which other containers can use too. It can be read-only.
- **A [virtual file](../using/vfs/README.md):** there is no file in a file system. A *driver*, which is a part of Ocre or of your application, answers each `open()`, `read()`, `write()` and `poll()`.

The first two are short forms of a driver too, [`bind`](../using/vfs/drivers/bind.md).

Virtual files are how a container gets something that WASI does not have. It does not need functions of Ocre, and does not know what is behind the path. The same image can get something else there on another device, as long as it serves the [protocol](../using/vfs/protocols/README.md) that the image asks for. This works in the same way on a microcontroller and on Linux, where the driver runs in the process of the container.

## On a microcontroller

There is one program, the firmware. It has the drivers, the operating system, the Ocre Library, and usually the shell. Each container is a thread of it. This is the same with NuttX and with Zephyr:

```mermaid
flowchart TB
    subgraph firmware [Firmware]
        cmd["The <code>ocre</code> command,<br>in a shell"] -- requests --> server["Server"]
        server --> c1["Container<br>(a thread)"] & c2["Another container<br>(a thread)"]
        c1 & c2 --> log["Logs, in RAM"]
    end
    server --- dir[("Working directory, in the flash:<br>images, volumes and settings")]
    registry[("Container registry")] -- images --> server
```

- The images, the volumes and the files of the containers are in a file system in the flash. They are still there after a restart.
- The settings of the containers are there too, so the same containers are there after a [restart](../building/samples/firmware.md#after-a-restart-of-the-device). They are only written when somebody creates, removes, starts or stops a container, and never when a container exits or starts again by itself, because this would wear out the flash. For your own application, this is an [option](../building/application/ContainerLifetime.md#containers-after-a-restart).
- If a container has a [restart policy](../using/cli/ocre.md#ocre-container-create), it starts again by itself. There is no other thread that watches the containers.
- The [logs](../using/cli/ocre.md#ocre-container-logs) are only in RAM, because writing all the output to the flash would wear it out.
- All the shells share the same context, which is in the server. The `ocre` command only sends [requests](ControlProtocol.md) to it, as on Linux. So a container that was started in the console can be stopped in the one over the network, with SSH.
- The containers have a lower [priority](../using/modes/monolithic.md#priority) than the server. So one that computes all the time does not block it. In our firmware, this is also true for the shell.
- `ocre stop`, `ocre kill` and `ocre pause` need the runtime engine, because there is no process that the system could end or suspend. There is [one type of container](../containers/WritingContainers.md#aot-images) for which they do not work.

The difference is where the server is:

- **NuttX:** in [`ocred`](../using/modes/monolithic.md#on-nuttx), a program that has to be started, and all the containers end with it. When `ocred` starts again, it has the same containers, as after a restart of the device.
- **Zephyr:** in a thread of the only program that there is.

If your product does not need a shell, leave it out, and call the library from your own code. Check how to do it with [NuttX](../building/application/CustomNuttxApplication.md) and with [Zephyr](../building/application/CustomZephyrApplication.md).

## On Linux

Each container has two processes:

- The **process of the container** has the runtime engine, and nothing else to do.
- Its **supervisor** is very small. It starts the other process, waits until it ends, writes the output to the log, and starts it again if there is a [restart policy](../using/modes/daemonless.md#restart-policy).

```mermaid
flowchart TB
    cmd["The <code>ocre</code> command,<br>in a shell"] -- requests --> server["Daemon <code>ocred</code>,<br>with a helper for each request"]
    server --> s1[Supervisor] & s2[Supervisor]
    s1 --> c1["Container<br>(a process)"]
    s2 --> c2["Another container<br>(a process)"]
    server --- dir[("Working directory, on the disk:<br>images, volumes, settings and logs")]
    registry[("Container registry")] -- images --> server
```

These are all the processes. `ps -ef` shows the names, and `ps -e`, `top` and `pkill` use the short ones:

| Process | How many | Name | Short name |
|---|---|---|---|
| Daemon | One | Its command line, such as `ocred -w /var/lib/ocre` | `ocred` |
| Helper | One for each request that is not finished, such as the one of `ocre run` without `-d` | `ocred: request start web` | `ocred-request` |
| Remote connection | One for each client over the network, while it is connected | `ocred: remote 192.168.1.5` | `ocred-remote` |
| Supervisor | One for each container that runs | `ocre: supervisor web` | `ocre-supervisor` |
| Process of the container | One for each container that runs | `ocre: container web (ghcr.io/user/hello:1.0)` | `ocre-container` |

So a container that runs in the background has two processes, and it has them also without the daemon. The names never have the arguments or the environment variables of a container, because every user of the computer can see them. The command that you type is one more process, and everybody can see its arguments while it runs. So for a password, set the variable before, and use [`-e NAME`](../using/cli/ocre.md#ocre-container-create) without a value.

The daemon could do the work of the helpers itself, but a process for each request is better:

- A request that takes long, such as a download, does not block the others.
- If a request crashes, for example because of an image that is not valid, only this request fails.
- The daemon has a single thread. So it can create the supervisors safely with `fork()`, which only copies the thread that calls it.
- Without the daemon, `ocre` runs the same code.
- When the daemon is stopped, the containers are stopped too, and the helpers still tell their clients how they have ended.

A client keeps its connection for all its requests, and the daemon waits for the next one. So `ocre run` only connects once, which makes [remote control](../using/RemoteControl.md) faster.

There is no other process that knows everything. What Ocre knows about a container is in the files of its directory, and in its supervisor while it runs. So if the daemon crashes, the containers keep running, and the next daemon controls them.

When the system shuts down, or when the daemon is stopped, the containers are [asked to end](../using/modes/daemonless.md#signals-of-the-operating-system) first, so that they can save their data.

Without the daemon, `ocre` does the work of the helper by itself. This is the only difference between how the two programs run the containers. [Daemon or daemonless](../using/Packages.md#daemon-or-daemonless) compares how they are used.

This is what happens in `ocre run`:

```mermaid
sequenceDiagram
    participant U as ocre
    participant H as Helper, or ocre itself
    participant S as Supervisor
    participant C as Process of the container
    U->>H: create
    H->>H: check the image and its needs, and save the settings
    U->>H: start
    H->>S: start the supervisor
    S->>C: start the process
    C->>C: load the program of the image, and run it
    C-->>S: output
    S-->>U: output, also to the log
    C-->>S: exit code
    S->>S: save the exit status
    S-->>U: it has exited
```

If the image is not here, `ocre` first asks for its download, with a separate request before `create`.

### Why there are so many processes

- **A crash stays in one container.** A runtime engine is a large program that executes code from others. If it has an error, only the process of this container ends, and the supervisor still knows how.
- **`ocre kill` always works,** also if the runtime engine does not react anymore. The system ends its process.
- **The memory is free after a container ends,** because its process does not exist anymore.

It costs less than 1 MB of memory for each container, in addition to what the container itself needs. On a microcontroller there are no processes, so there the containers are threads.

## What separates a container from the rest

A container is not a virtual machine, and it is not like a container of Docker, which uses functions of the Linux kernel. What separates it from the rest is WebAssembly:

- It can only read and write its own memory. The runtime engine checks each access.
- It cannot call the operating system. It only has the functions of WASI, and Ocre decides what they give access to.
- It starts with nothing: no files, no network. Each [capability](../containers/WritingContainers.md#capabilities), mount and [virtual file](../using/vfs/README.md) is given when it is created, by whoever creates it. The image can only [ask](../containers/ImageFormat.md#needs) for them. There are two exceptions, which give access to nothing outside of the container: the [files of the image](../containers/ImageFormat.md#files-of-an-image), which are read-only, and the [automatic mounts](../containers/ImageFormat.md#automatic-mounts), such as random numbers.

What this does not do:

- It does not protect from an [AOT program](../containers/WritingContainers.md#aot-images). This is native code, which could do everything that Ocre can do.
- There is [no limit](../containers/WritingContainers.md#limits) for the time of the processor, for the memory, or for the space in a volume. So a container can make the others slow, and they can fail because nothing is left for them.
- An error in the runtime engine could allow a container to leave it. On Linux it would then have the permissions of the user that runs Ocre, and on a microcontroller, access to everything. So only run images from somebody that you trust, and keep Ocre up to date. With [signatures](../using/SignedImages.md#only-run-signed-images), Ocre checks who has made an image.

If you find a problem of this type, please [report it in private](../../.github/SECURITY.md).
