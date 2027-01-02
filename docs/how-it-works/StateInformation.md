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
- `trust`, on NuttX and Zephyr, if you create it: the [public keys](../using/SignedImages.md#trust-a-key) that sign images. On Linux, this is [`/etc/ocre/trust`](#the-settings-of-the-administrator)
- `buses`, on Linux, once a container used the driver [`messages`](../using/vfs/drivers/messages.md), was a server with [`stream`](../using/vfs/drivers/stream.md), or used [`pipe`](../using/vfs/drivers/pipe.md)

There can also be these files:

- `auth.json`: what [`ocre login`](../using/cli/ocre.md#ocre-login) has saved, in the format of Docker and Podman. The passwords are not encrypted. On Linux, only the user of Ocre can read it
- `registries`, on NuttX and Zephyr, if you create it: [what is special about a registry](../using/Images.md#certificates-mirrors-and-http). On Linux, this is [`/etc/ocre/registries`](#the-settings-of-the-administrator)
- `shared-heap`, on Linux, once a container used [`ocre:shared_heap`](../containers/WritingContainers.md#capabilities): a random number, which tells the containers of this directory which memory is theirs. The memory itself is not here. It stays until the system restarts

### The settings of the administrator

On Linux, `trust` and `registries` are not in this directory, because the user of Ocre must not change them. With the packages, they are in `/etc/ocre`. If you have built Ocre yourself, without [`OCRE_SYSTEM_PATHS`](../building/Linux.md#build-options), they are in `src/ocre/etc/ocre` of the current directory.

### The lock

On Linux and NuttX, it also holds a `.lock` file. An Ocre context keeps its containers in memory, so only one process at a time can create a context in a directory: while one holds the lock, `ocre_create_context()` fails in the others, with the code `OCRE_ERROR_IN_USE`. The lock is released when the context is destroyed or the process exits.

The [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs on Linux keep everything about the containers in this directory, in the same format. The daemon needs the directory only for itself, but any number of daemonless `ocre` commands can use it at the same time. The containers that are running do not hold the lock.

### `images`

This directory holds the [images](../using/Images.md) that are here:

```text
images/
  names
  sha256-4f1d6c1fb1a6.../
    index
    manifest
    config
    signature
    info
  layers/
    7d59d4245d3a...
```

| File | What it is |
|------|------------|
| `names` | A line `NAME=DIGEST` for each name, such as `ghcr.io/user/hello:1.0=sha256:4f1d...`. Two names can have the same digest |
| `sha256-HEX` | A directory for each image. `HEX` are the 64 digits of its digest |
| `index`, `manifest`, `config` | The JSON files of the image, exactly as they came. `index` is only there if the image has one |
| `signature` | The [signatures](../containers/ImageFormat.md#signatures), as they came, up to 8. Each one is a JSON text with a zero byte after it. Only if the image has one |
| `info` | What Ocre needs from them, as a list of `name=value` in the format of the [settings of a container](#settings-of-a-container). It is written last. A directory without it is not an image |
| `layers/HEX` | A layer, as a tar file without compression. `HEX` is its digest. If two images have the same layer, it is only here once |
| `layers/HEX.gz` | On Linux, a layer as it came, if it was compressed. Here, `HEX` is the digest of the compressed file, because the same layer can be compressed in several ways. `ocre save` needs it |

- The images are managed by Ocre. Do not write here yourself: use [`ocre load`](../using/cli/ocre.md#ocre-image-load), or [`ocre-image store`](../using/cli/ocre-image.md#ocre-image-store) for a new directory that no Ocre uses yet.
- While an image is downloaded or loaded, its files are in a directory whose name begins with a `.`. If the power is lost, it is removed at the next start.
- An image without a name stays as long as a container uses it.
- To back up an image, use [`ocre save`](../using/cli/ocre.md#ocre-image-save).
- **A `.wasm` file in this directory** comes from a version before 0.9.0. It is not an image anymore. `ocre images` ends with a line about it, and `ocre image rm NAME.wasm` removes it. The containers that used it have the status `ERROR`. [Convert it](../containers/BuildingImages.md#convert-a-compiled-wasm-file), and create the containers again:

  ```text
  Images of older versions, which cannot be used anymore: hello.wasm
  To remove one: ocre image rm NAME
  ```

### `containers`

Holds one subdirectory for each container that has the `filesystem` capability, or that is saved. Its name is the container ID. With `filesystem`, the directory `rootfs` in it is the root directory of the container.

This gives the container a storage that is kept when it exits and starts again. It is removed when the container is removed.

This directory is managed by Ocre and the user is not expected to manually edit or modify files there, especially when the container is running.

What is left here by a process that did not exit cleanly is removed when the Ocre Library creates a new context, and when the daemon starts. The daemon and daemonless programs on Linux also do it with `ocre create`, `ocre run`, `ocre pull`, `ocre load` and `ocre image prune`, and at boot. If another process creates a container at the same time, they do not wait for it, and a later one of these commands does it. Only the directories with a `config` file stay.

#### Ocre Library

In your own application, and with the [monolithic mode](../using/modes/monolithic.md), the containers are only saved with an option of the build. If it is set, which is `CONFIG_OCRE_KEEP_CONTAINERS` on NuttX and Zephyr, and `OCRE_KEEP_CONTAINERS` on [Linux](../building/application/CustomLinuxApplication.md#containers-after-a-restart-of-your-application), there is a subdirectory for every container, except for the ones that were created with `auto_remove`. It has these files:

- `config`: The settings of the container, in the same [format](#settings-of-a-container) as on Linux.
- `restart`: Only if the container has the restart policy `always` or `unless-stopped`, and has to start after a restart of the device. It is empty. For `always`, it is written the first time that the container is started, and it stays. For `unless-stopped`, it is removed if the user stops the container.
- `rootfs`: Root filesystem, only for the containers with the `filesystem` capability.
- `volumes`: Only with this capability, and if a [volume of the image](../using/Images.md#volumes-of-an-image) is inside a directory that the image has too. The copies of these volumes are here, and the other ones are in `rootfs`.

This is less than what the programs for Linux save, because each write wears out the flash. [What is written](../building/application/ContainerLifetime.md#what-is-written-to-the-flash) explains when this happens.

#### Daemon and daemonless on Linux

In the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs on Linux, there is a subdirectory for every container, and it is only removed with `ocre rm`, or when the container exits if it was created with `--rm`. It has these files:

- `config`: The settings of the container. Check their [format](#settings-of-a-container). The supervisor of the container locks this file for as long as it exists.
- `status`: Exit status of the last run, in the same format as `ocre_container_wait()`. If the container was stopped or killed, the word `stopped` follows after a space. It is -1 while the container runs, so this is also what is left if its supervisor is killed, or if the system restarts. `ocre wait` then says that the container was killed. This file does not exist if the container was never started.
- `ctl`: Control socket, only while the container runs.
- `log` and `log.old`: Output of the container since the user last started it. If it starts again because of its restart policy, the new output is added. When `log` is full, it replaces `log.old`. If the disk is full for some time, a line in the log says that something is missing there. If it is still full when the container ends, this line is missing too. These are not text files: use [`ocre logs`](../using/cli/ocre.md#ocre-container-logs) to read them.
- `restart`: Only if the container has a [restart policy](../using/cli/ocre.md#ocre-container-create), and the user wants it to be running. It is empty. `ocre kill` removes it. It is still there if the system restarts, or if the daemon is stopped, so it is known which containers with the policy `unless-stopped` should [start at boot](../using/cli/ocre.md#start-at-boot).
- `rootfs`: Root filesystem, only for the containers with the `filesystem` capability.
- `volumes`: Only with this capability, and if a [volume of the image](../using/Images.md#volumes-of-an-image) is inside a directory that the image has too. The copies of these volumes are here, and the other ones are in `rootfs`.

The container can only access `rootfs`, and each directory of `volumes` that is a volume. The volumes are not in `rootfs`, because the container could put a link to another directory there, and Ocre would mount that one at the next start.

##### Settings of a container

The `config` file has what was chosen when the container was created. It is a list of settings in the form `name=value`. Each one ends with a zero byte, so a value can have any other character, including line breaks. To read it:

```sh
tr '\0' '\n' < config
```

| Name          | Value                                                       | Can be repeated |
| ------------- | ----------------------------------------------------------- | --------------- |
| `image`       | Name of the image, as the user wrote it                     | No              |
| `image_digest` | Digest of the image. The container always uses this one, also if the name moves to another image | No |
| `runtime`     | The runtime engine that was chosen. On NuttX and Zephyr, and with the Ocre Library, it is always there. If missing, Ocre [chooses it for the image](../containers/ImageFormat.md#the-runtime-engine) at each start | No |
| `detached`    | `1` if the container runs in the background                 | No              |
| `auto_remove` | `1` if the container is removed when it exits               | No              |
| `interactive` | `1` if the input of a detached container is kept open       | No              |
| `restart`     | Restart policy, as in the `--restart` option                | No              |
| `entrypoint`  | The program, as in the option `--entrypoint`. Empty if the one of the image was removed | No |
| `arg`         | Argument                                                    | Yes             |
| `env`         | Environment variable, as `NAME=VALUE`, or only `NAME` to remove the one of the image | Yes             |
| `capability`  | [Capability](../containers/WritingContainers.md#capabilities)             | Yes             |
| `mount`       | Mount, as `SOURCE:DESTINATION[:ro]`                         | Yes             |
| `device`      | [Virtual file](../using/vfs/Mounting.md), as `PATH=DRIVER[,OPTION[=VALUE]]...`. Also the ones that Ocre has [mounted by itself](../containers/ImageFormat.md#automatic-mounts) | Yes   |
| `no_need`     | A need of the image that was switched off with `--no-need`  | Yes             |

All of them are optional, except `image` and `image_digest`. What comes from the image, such as its environment variables, is not here: Ocre reads it from the image at each start. The ID of the container is the name of its directory. The environment variables can have secrets, so only the user that created the container can read this file.

A new version of Ocre must be able to load the containers that an old one saved. So a new setting gets a new name, and it has its default value if it is missing. The meaning of the existing names never changes. The names that Ocre does not know are ignored.

### `volumes`

Holds one subdirectory for each named volume, with the files that are in it. A volume is created together with the first container that has it in its mounts, as in `my-data:/data`. More than one container can use the same volume, also at the same time.

If the image has [files](../containers/ImageFormat.md#volumes) at this path, they are copied then, except for a read-only mount:

- **A new volume** is first a hidden directory, and gets its name when it has all the files. So after a power loss, it is complete or not there.
- **A volume that exists and is empty** gets the files from the hidden directory `.=NAME`. If the power is lost in the middle, Ocre moves the rest before another container gets the volume.

If the container cannot be created after this, for example because its image has no valid program, the volume stays, because another container could already use it.

Ocre never removes a volume by itself. Use `ocre volume rm`, which refuses to remove a volume that a container uses.

### `buses`

Holds one subdirectory for each bus of the drivers [`messages`](../using/vfs/drivers/messages.md), [`stream`](../using/vfs/drivers/stream.md) and [`pipe`](../using/vfs/drivers/pipe.md). In it, there is a named pipe for each open file of `messages`, a named pipe and a socket for each server of `stream`, and three named pipes for each one of `pipe`. This is how the containers find each other. The data is never saved: it is only in memory. On NuttX and Zephyr, this directory does not exist.

They are removed when the container closes the file. If its process was killed, another container that uses the bus removes them later. When no container runs, this directory can be deleted.
