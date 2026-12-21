<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# State information directory

## Location

The state information directory holds non-volatile data used by an Ocre context.

It can be customized by passing a different workspace directory to the `ocre_create_context` function is called.

When this function is called with `NULL` workspace, the default is:

- Zephyr: `/lfs/ocre`
- Linux: `src/ocre/var/lib/ocre`, relative to the current directory

## Structure

The structure of this directory is described below. Currently it holds these directories:

- `images`
- `containers`
- `volumes`, once there is a volume

On Linux, it also holds a `.lock` file. An Ocre context keeps its containers in memory, so only one process at a time can create a context in a directory: while one holds the lock, `ocre_create_context` fails in the others. The lock is released when the context is destroyed or the process exits.

The exception is the [daemonless](programs/daemonless.md) program on Linux, which keeps everything about the containers in this directory. So any number of `ocre` commands and containers can use it at the same time, but not together with a context of another process, like the `ocred` daemon.

### `images`

This directory holds the images available for local execution.

In the [firmware](samples/firmware.md) sample, and in the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs, this is managed by [Ocre CLI](OcreCli.md). The user can add or remove files in this directory but they must be careful to avoid race conditions.

### `containers`

Holds one subdirectory named after the container id, for each of the created containers with the `filesystem` runtime engine capability. The `rootfs` directory inside it is mounted as the root filesystem of the container.

This is used to provide a non-volatile storage to the container. It gets removed when the container is removed (but not on container restart).

This directory is managed by Ocre and the user is not expected to manually edit or modify files there, especially when the container is running.

On Linux, the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs also have the output of the container since it was last started here, in the `log` and `log.old` files. It is not plain text: use `ocre logs` to read it. So, in these programs, the subdirectory can exist even without the `filesystem` capability.

What is left here by a process that did not exit cleanly is removed when a new context is created.

#### Daemonless on Linux

In the [daemonless](programs/daemonless.md) program on Linux, there is a subdirectory for every container, and it is only removed with `ocre rm`, or when the container exits if it was created with `--rm`. It has these files:

- `config`: What was requested when the container was created: image, runtime, arguments, environment variables, capabilities and mounts. It is encoded in CBOR.
- `state`: Status, PID of the process that runs the container, and exit status, in the same format as `ocre_container_wait()`.
- `lock`: Locked for as long as the container runs. It has a copy of the state.
- `ctl`: Control socket, only while the container runs. The `ocre` command uses it to kill the container, for example.
- `rootfs`: Root filesystem, only for the containers with the `filesystem` capability.

The container can only access `rootfs`.

### `volumes`

Holds one subdirectory for each named volume, with the files that are in it. A volume is created together with the first container that has it in its mounts, as in `my-data:/data`. More than one container can use the same volume, also at the same time.

Ocre never removes a volume by itself. Use `ocre volume rm`, or delete its directory, when no container uses it.
