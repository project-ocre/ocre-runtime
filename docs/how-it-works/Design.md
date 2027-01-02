<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Design

This page is about the inside of the Ocre Library, for developers who use or change it: its components, and the life of a container in it. [Architecture](Architecture.md) is about Ocre as a whole, with its modes and processes.

## Components

| Component | Directory | What it has |
|-----------|-----------|-------------|
| **Ocre Core** | `src/ocre` | The library itself: contexts, containers, volumes, and the logs in RAM. Its API is in `<ocre/ocre.h>` |
| **Images** | `src/ocre/oci` | A part of Ocre Core. It checks the names, reads the [format](../containers/ImageFormat.md) from a registry or a file, compares the digests, stores the layers, and compares what an image needs with what is given. The registry is in its own library, `OcrePull`, because not all the programs download |
| **Ocre Runtime** | `src/runtime` | The interface of the [runtime engines](../building/application/CustomRuntime.md), and the built-in one, `wamr/wasip1`. It uses [WAMR](https://github.com/bytecodealliance/wasm-micro-runtime) to run WebAssembly with WASI preview 1 |
| **Ocre VFS** | `src/vfs` | The [virtual files](../using/vfs/README.md): which driver serves each path, and the drivers. Their interface is in `<ocre/vfs.h>`. The drivers know nothing about the runtime engine |
| **Ocre Platform** | `src/platform` | What is different on each system. Check [what it must provide](Platform.md), and how this is done on [Linux](Platform.md#linux), [NuttX](Platform.md#nuttx) and [Zephyr](Platform.md#zephyr) |
| **Ocre Common** | `src/common` | The [version](../contributing/Versioning.md), and what all the others use |
| **Ocre Shell** | `src/shell` | The [`ocre` command line](../using/cli/ocre.md), for all the programs. It calls the functions of a client, which sends [messages](ControlProtocol.md) to what runs the containers |

The programs that use the library are not a part of it: `src/programs`, with the ones for the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md), and the command of the [monolithic mode](../using/modes/monolithic.md), `src/ipc` for the [messages](ControlProtocol.md) between the `ocre` command and what runs the containers, and the examples in `src/samples`.

```mermaid
flowchart TB
    app[Your application] --> core
    shell[Ocre Shell] --> client[Client]
    client -- messages --> server[Server or supervisor]
    server --> core[Ocre Core]
    core --> interface[Interface of the runtime engines]
    builtin[wamr/wasip1] -. implements .-> interface
    custom[Your runtime engine] -. implements .-> interface
    builtin --> vfs[Ocre VFS]
    core & builtin & vfs --> platform[Ocre Platform]
```

## Library, contexts and containers

The library has **contexts**, and each context has **containers**:

- `ocre_initialize()` comes first. It prepares the built-in runtime engine, and the ones that your application adds. `ocre_deinitialize()` is the opposite, and also destroys the contexts that are left.
- `ocre_create_context()` creates a context. It belongs to a [working directory](StateInformation.md), with the images, the volumes and the files of the containers. Two contexts cannot use the same directory at the same time.
- `ocre_context_pull_image()`, `ocre_context_load_image()` and `ocre_context_download_image()` add an image to a context.
- `ocre_context_create_container()` creates a container in a context, from an image and more settings: arguments, environment variables, [capabilities](../containers/WritingContainers.md#capabilities), mounts and [virtual files](../using/vfs/README.md).

When a context is destroyed, its containers are killed and removed. If one of them is still running 5 seconds after that, `ocre_destroy_context()` fails. The context can still be used, but its other containers do not run anymore. The images and the volumes stay. With the [option to keep them](../building/application/ContainerLifetime.md#containers-after-a-restart), the containers also stay in the working directory, except for the ones with `auto_remove`, and the next context has them again.

Each container runs in a thread of your application. The functions of a context and of a container can be used from several threads at the same time. `ocre_initialize()` and `ocre_deinitialize()` cannot: call them while no other thread uses the library.

All the functions are in the header files `ocre/library.h`, `ocre/context.h` and `ocre/container.h`, and in the API reference of the [rendered documentation](../contributing/RenderDocs.md). Include all of them with `<ocre/ocre.h>`. [Ocre Library](../building/application/OcreLibrary.md) shows how to use them.

## Virtual files

The built-in runtime engine replaces the functions of WASI for files, in `src/runtime/wamr-wasip1/wasi_vfs.c`. The new ones serve the virtual files with Ocre VFS, and call the original ones for everything else. [Virtual files (VFS)](VirtualFiles.md) explains how this works.

## Images

An image is not unpacked. A layer stays a tar file. The runtime engine gets the position of the program in it, and [a driver](VirtualFiles.md#the-files-of-an-image) serves the other files. This has three reasons:

- The program is only stored once, and `ocre save` gives an image with the same digest.
- Nothing from an image becomes a file of the system. So a path with `..`, a link or a device in it cannot do any harm.
- After a power loss, there is either a complete file or none. [Hidden files](StateInformation.md#images) are removed at the next start.

This is the order when an image is loaded:

1. The files of the layout are read in the order in which they arrive. Each one goes into a hidden directory. If the file begins with `index.json`, Ocre already knows which parts it needs: it skips the others, and stops before the layers if there is not enough space.
2. The index, to choose the [platform](../containers/ImageFormat.md#which-platform-of-an-index).
3. The manifest and the config. Ocre checks the platform, the runtime engine, and if the labels are valid.
4. The layers. Ocre reads the list of their files, and checks the program.
5. The files with the settings, and at the end the name. Only then the image exists.

From a registry, it is the same, but Ocre asks for each part when it needs it. So everything that can fail comes before the layers, which are large: the platform, the runtime engine, the signature if only signed images are accepted, and the space. What is already here is not downloaded again.

## Life of a container

An Ocre container can be in one of the following states:

- **Created**: The container has been created but not yet started.
- **Running**: The container is currently running and executing.
- **Paused**: The container has been paused and is not running.
- **Exited**: The container has ended by itself, also because of an error in it.
- **Stopped**: The container has ended after `ocre_container_stop()` or `ocre_container_kill()`.
- **Error**: The container was [kept](StateInformation.md#ocre-library) and cannot be used anymore, for example because its runtime engine is not in this version. It can only be removed. An error in the code of the container does not lead to this state, but to **Exited**, and its exit status is `OCRE_SIGNAL_ABORT`. And if a container cannot be started because of an internal error, for example without memory for its thread, `ocre_container_start()` fails and the state stays the same, so it can be started later.
- **Unknown**: The container was removed, but somebody still holds a pointer to it, from `ocre_context_hold_container()`. Only its ID and its image can still be read.

`ocre_container_stop()` asks the container to end, and `ocre_container_kill()` ends it immediately. Both return before the container has ended, so use `ocre_container_wait()` before you remove it or start it again. After `ocre_container_stop()`, it is possible that it never ends, so wait for some time and then kill it. `ocre_container_stop_and_wait()` does all of this, and `ocre_container_kill_and_wait()` kills and waits. Prefer these two if other threads or clients use the same container: they never touch a run that somebody else has started in the meantime.

Both also work for a paused container: it continues, so that it can end.

**Exited** and **Stopped** stay until the next start. In both, the container can be started again or removed. The exit status does not tell the difference: a container that is asked to end can choose its exit code.

A detached container can have a restart policy, but not together with `auto_remove`: then it is not created. After it exits, it is **Exited**, and its thread waits until it is time to run it again. All the functions can be used in the meantime. `ocre_container_stop()` and `ocre_container_kill()` end this, and then it is **Stopped**. `ocre_container_start()` starts it at once.

A container that was created with `auto_remove` is removed when it exits. The thread of the container does this. The container is **Running** until it is gone, and only then `ocre_container_start()` and `ocre_container_wait()` return. If it cannot be started, `ocre_container_start()` removes it. A pointer to a container is valid until the container is removed. To use a detached container with `auto_remove` after it was started, call `ocre_context_hold_container()` **before** `ocre_container_start()`, because it can already be gone when this returns. If another thread can remove the container, call it as soon as you have the pointer. It fails if the container is already gone. Call `ocre_container_release()` when you do not need the pointer anymore.

`ocre_container_pause()` does not wait until the container has stopped. The built-in runtime engine stops each of its threads at the next jump or call in the code, or at the end of the call to the system that it is waiting for. With the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md), the system suspends the process of the container instead.

`ocre_container_wait()`, `ocre_container_start_and_wait()`, `ocre_container_stop_and_wait()`, `ocre_container_kill_and_wait()` and `ocre_container_logs()` can wait for a long time. Another part of your program can [cancel the call](../building/application/OcreLibrary.md#cancel-a-call-that-waits). This only ends the wait, and not the container. After `ocre_container_stop_and_wait()`, the container was already asked to end, but it is not killed anymore if it does not. After `ocre_container_kill_and_wait()`, it still ends.

A runtime engine may not support `ocre_container_stop()`, `ocre_container_pause()` and `ocre_container_unpause()`. Then they fail. The built-in one supports all of them, with a limit for [AOT images](../containers/WritingContainers.md#aot-images).

The exit status given by `ocre_container_wait()` tells how the container ended. It has the same format as the one of `waitpid()`, and it is read with similar macros, which are available on all the platforms:

```c
int status;

if (ocre_container_wait(container, &status, -1, NULL) == 0) {
    if (OCRE_WIFEXITED(status)) {
        /* It ended by itself */
        printf("exit code %d\n", OCRE_WEXITSTATUS(status));
    } else if (OCRE_WIFSIGNALED(status)) {
        /* OCRE_SIGNAL_KILL if it was killed, OCRE_SIGNAL_TERM if it was stopped, and OCRE_SIGNAL_ABORT if it was
         * aborted by an error */
        printf("terminated by signal %d\n", OCRE_WTERMSIG(status));
    }
}
```

As in POSIX, only the lowest 8 bits of the exit code are kept. A container that could not be executed exits with code 127 (`OCRE_EXIT_CODE_NOT_EXECUTED`). With the [client library](../building/application/ClientLibrary.md) of the daemon, the signal can also be another one of the system, such as 11, if the process of the container crashed.

This diagram has the usual states, and what changes them:

```mermaid
stateDiagram-v2
    direction LR
    [*] --> Created : create
    Created --> Running : start
    Running --> Paused : pause
    Paused --> Running : unpause, stop, kill
    Running --> Exited : ends by itself
    Running --> Stopped : ends after stop, kill
    Exited --> Running : start
    Stopped --> Running : start
```

| In the diagram | What it is |
|----------------|------------|
| create | `ocre_context_create_container()` |
| start | `ocre_container_start()`. From **Exited**, also the restart policy |
| pause | `ocre_container_pause()` |
| unpause, stop, kill | `ocre_container_unpause()`, `ocre_container_stop()` or `ocre_container_kill()`. After the last two, the container continues so that it can end |
| ends by itself | Its program ends, or has an error |
| ends after stop, kill | The same, but after `ocre_container_stop()` or `ocre_container_kill()` |

Five things are not in the diagram, to keep it simple:

- `ocre_context_remove_container()` removes a container that is **Created**, **Exited**, **Stopped** or in **Error**.
- `ocre_container_stop()` and `ocre_container_kill()` change **Exited** to **Stopped** if the restart policy was about to start the container again.
- A container with `auto_remove` is removed when it ends, directly from **Running**.
- A container that was kept, but cannot be used anymore, begins in **Error**.
- A container that was removed, but that somebody still holds, is **Unknown**.
