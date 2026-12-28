<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# State information

This page describes the files that Ocre keeps, and where. It is for anyone who uses the Ocre Library, or wants to know what the `ocre` command writes.

The state information directory holds the data that an Ocre context keeps: the images, the volumes and the files of the containers. The other pages call it the **working directory**. It is the same directory.

## Location

It is the directory that is given to `ocre_create_context()`. When this function is called with `NULL`, the default is:

- Linux: `src/ocre/var/lib/ocre`, relative to the current directory. The [packages](../using/Packages.md#files) have other ones: `/var/lib/ocre` for the daemon, and `~/.local/share/ocre` for each user of daemonless
- NuttX: `/data/ocre`. It can be changed in the [configuration](../building/application/NuttxConfiguration.md#storage)
- Zephyr: `/lfs/ocre`. It can be changed in the [configuration](../building/application/ZephyrConfiguration.md#storage)

## Structure

The structure of this directory is described below. Currently it holds these directories:

- `images`
- `containers`
- `volumes`, once there is a volume
- `buses`, on Linux, once a container used the driver [`messages`](../using/vfs/drivers/messages.md), was a server with [`stream`](../using/vfs/drivers/stream.md), or used [`pipe`](../using/vfs/drivers/pipe.md)

On Linux and NuttX, it also holds a `.lock` file. An Ocre context keeps its containers in memory, so only one process at a time can create a context in a directory: while one holds the lock, `ocre_create_context()` fails in the others, with the code `OCRE_ERROR_IN_USE`. The lock is released when the context is destroyed or the process exits.

The [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs on Linux keep everything about the containers in this directory, in the same format. The daemon needs the directory only for itself, but any number of daemonless `ocre` commands can use it at the same time. The containers that are running do not hold the lock.

### `images`

This directory holds the images available for local execution.

With the [`ocre` command](../using/cli/ocre.md), `ocre pull` and `ocre image rm` manage it. The user can add or remove files in this directory but they must be careful to avoid race conditions.

### `containers`

Holds one subdirectory for each container that has the `filesystem` capability, or that is saved. Its name is the container ID. With `filesystem`, the directory `rootfs` in it is the root directory of the container.

This gives the container a storage that is kept when it exits and starts again. It is removed when the container is removed.

This directory is managed by Ocre and the user is not expected to manually edit or modify files there, especially when the container is running.

What is left here by a process that did not exit cleanly is removed when the Ocre Library creates a new context, or when the daemon starts. Only the directories with a `config` file stay.

#### Ocre Library

In your own application, and with the [monolithic mode](../using/modes/monolithic.md), the containers are only saved with an option of the build. If it is set, which is `CONFIG_OCRE_KEEP_CONTAINERS` on NuttX and Zephyr, and `OCRE_KEEP_CONTAINERS` on [Linux](../building/application/CustomLinuxApplication.md#containers-after-a-restart-of-your-application), there is a subdirectory for every container, except for the ones that were created with `auto_remove`. It has these files:

- `config`: The settings of the container, in the same [format](#settings-of-a-container) as on Linux.
- `restart`: Only if the container has the restart policy `always` or `unless-stopped`, and has to start after a restart of the device. It is empty. For `always`, it is written the first time that the container is started, and it stays. For `unless-stopped`, it is removed if the user stops the container.
- `rootfs`: Root filesystem, only for the containers with the `filesystem` capability.

This is less than what the programs for Linux save, because each write wears out the flash. [What is written](../building/application/ContainerLifetime.md#what-is-written-to-the-flash) explains when this happens.

#### Daemon and daemonless on Linux

In the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs on Linux, there is a subdirectory for every container, and it is only removed with `ocre rm`, or when the container exits if it was created with `--rm`. It has these files:

- `config`: The settings of the container. Check their [format](#settings-of-a-container). The supervisor of the container locks this file for as long as it exists.
- `status`: Exit status of the last run, in the same format as `ocre_container_wait()`. If the container was stopped or killed, the word `stopped` follows after a space. It is -1 while the container runs, so this is also what is left if its supervisor is killed, or if the system restarts. `ocre wait` then says that the container was killed. This file does not exist if the container was never started.
- `ctl`: Control socket, only while the container runs.
- `log` and `log.old`: Output of the container since the user last started it. If it starts again because of its restart policy, the new output is added. When `log` is full, it replaces `log.old`. These are not text files: use [`ocre logs`](../using/cli/ocre.md#container-logs) to read them.
- `restart`: Only if the container has a [restart policy](../using/cli/ocre.md#container-create), and the user wants it to be running. It is empty. `ocre kill` removes it. It is still there if the system restarts, or if the daemon is stopped, so it is known which containers with the policy `unless-stopped` should [start at boot](../using/cli/ocre.md#start-at-boot).
- `rootfs`: Root filesystem, only for the containers with the `filesystem` capability.

The container can only access `rootfs`.

##### Settings of a container

The `config` file has what was chosen when the container was created. It is a list of settings in the form `name=value`. Each one ends with a zero byte, so a value can have any other character, including line breaks. To read it:

```sh
tr '\0' '\n' < config
```

| Name          | Value                                                       | Can be repeated |
| ------------- | ----------------------------------------------------------- | --------------- |
| `image`       | Name of the image                                           | No              |
| `runtime`     | Runtime engine. If missing, it is `wamr/wasip1`.           | No              |
| `detached`    | `1` if the container runs in the background                 | No              |
| `auto_remove` | `1` if the container is removed when it exits               | No              |
| `interactive` | `1` if the input of a detached container is kept open       | No              |
| `restart`     | Restart policy, as in the `--restart` option                | No              |
| `arg`         | Argument                                                    | Yes             |
| `env`         | Environment variable, as `NAME=VALUE`                       | Yes             |
| `capability`  | [Capability](../containers/WritingContainers.md#capabilities)             | Yes             |
| `mount`       | Mount, as `SOURCE:DESTINATION[:ro]`                         | Yes             |
| `device`      | [Virtual file](../using/vfs/Mounting.md), as `PATH=DRIVER[,OPTION[=VALUE]]...` | Yes   |

All of them are optional, except `image`. The ID of the container is the name of its directory. The environment variables can have secrets, so only the user that created the container can read this file.

A new version of Ocre must be able to load the containers that an old one saved. So a new setting gets a new name, and it has its default value if it is missing. The meaning of the existing names never changes. The names that Ocre does not know are ignored.

### `volumes`

Holds one subdirectory for each named volume, with the files that are in it. A volume is created together with the first container that has it in its mounts, as in `my-data:/data`. More than one container can use the same volume, also at the same time.

Ocre never removes a volume by itself. Use `ocre volume rm`, which refuses to remove a volume that a container uses.

### `buses`

Holds one subdirectory for each bus of the drivers [`messages`](../using/vfs/drivers/messages.md), [`stream`](../using/vfs/drivers/stream.md) and [`pipe`](../using/vfs/drivers/pipe.md). In it, there is a named pipe for each open file of `messages`, a named pipe and a socket for each server of `stream`, and three named pipes for each one of `pipe`. This is how the containers find each other. The data is never saved: it is only in memory. On NuttX and Zephyr, this directory does not exist.

They are removed when the container closes the file. If its process was killed, another container that uses the bus removes them later. When no container runs, this directory can be deleted.
