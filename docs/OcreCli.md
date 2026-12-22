<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre CLI

The ocre command line interface (CLI) is a powerful tool for interacting with the Ocre runtime. It provides a simple and intuitive way to manage and execute images within the Ocre environment.

It is designed to be familiar with docker command line, however there are some different options and behavior. And all the underlying mechanisms are simpler and different.

On Zephyr, it is a command of the shell in the [firmware](samples/firmware.md) sample. On Linux, there are two programs: [daemonless](programs/daemonless.md), and [daemon](programs/daemon.md), where `ocre` needs the `ocred` daemon to be running.

Below is a description of the available commands and options.

## General Commands

### `help`

Display help message and usage information.

Usage: `ocre help`

### `version`

Display version information including build details.

Usage: `ocre version`

Displays:

- Ocre version
- Mode: `daemon` or `daemonless`, depending on the sample. On Linux, both have a command line called `ocre`.
- Commit ID
- Build information
- Build date

### Global Options

Usage: `ocre [GLOBAL OPTIONS] COMMAND [COMMAND ARGS...]`

The current global options are defined:

```
  -v        Verbose mode
```

In Linux, the verbose mode prints to the standard error:

- In the [daemon](programs/daemon.md), the requests to the daemon and its responses. For the messages of the runtime, check the log of the daemon.
- In the [daemonless](programs/daemonless.md) program, the messages of the runtime when a container is created or started. They are mixed with the standard error of the container, so they are also in its logs.

The `OCRE_VERBOSE` environment variable, set to anything that is not empty, has the same effect. In Zephyr, the messages of the runtime depend on the configuration of the logging subsystem instead.

In Linux, there is one more option, which must come before all the others:

- `ocre -H SOCKET_PATH`, in the [daemon](programs/daemon.md), specifies the control socket of the daemon. The `OCRE_SOCKET` environment variable has the same effect.
- `ocre -w WORKDIR`, in the [daemonless](programs/daemonless.md) program, specifies the working directory.

## Container Management

### `container create`

Creates a container in the Ocre context.

Usage: `ocre container create [options] IMAGE [ARG...]`

Options:

```
  -d                       Creates a detached container
  -n CONTAINER_ID          Specifies a container ID
  -r RUNTIME               Specifies the runtime to use
  -v VOLUME:MOUNTPOINT     Adds a volume to be mounted into the container
  -v /ABSPATH:MOUNTPOINT   Adds a directory to be mounted into the container
  -k CAPABILITY            Adds a capability to the container
  -e VAR=VALUE             Sets an environment variable in the container
  --rm                     Removes the container when it exits
```

Options '-v', '-e', and '-k' can be supplied multiple times.

With `--rm`, the container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited. On Zephyr, `--rm` cannot be used with `-d`.

Note: Mount destinations must be absolute paths and cannot be '/'. Source paths must also be absolute. Anything else is the name of a [volume](#volume-management), which is created if it does not exist.

### `container run`

Creates and starts a container in the Ocre context.

Usage: `ocre container run [options] IMAGE [ARG...]`

Options:

```
  -d                       Creates a detached container
  -n CONTAINER_ID          Specifies a container ID
  -r RUNTIME               Specifies the runtime to use
  -v VOLUME:MOUNTPOINT     Adds a volume to be mounted into the container
  -v /ABSPATH:MOUNTPOINT   Adds a directory to be mounted into the container
  -k CAPABILITY            Adds a capability to the container
  -e VAR=VALUE             Sets an environment variable in the container
  --rm                     Removes the container when it exits
```

Options '-v', '-e', and '-k' can be supplied multiple times.

With `--rm`, the container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited. On Zephyr, `--rm` cannot be used with `-d`.

### `container start`

Starts a container in the Ocre context.

Usage: `ocre container start CONTAINER`

The container must be in CREATED or STOPPED status to be started.

This succeeds as soon as the container is started. If the container cannot be executed after this, for example because the host directory of a mount does not exist, it exits with code 127. Use `container wait` to get it.

### `container kill`

Kills a container in the Ocre context.

Usage: `ocre container kill CONTAINER`

The container must be in RUNNING status to be killed.

### `container wait`

Waits for a container to exit.

Usage: `ocre container wait CONTAINER`

Prints how the container ended, once it has finished executing:

| Value | Meaning |
|-------|---------|
| 0 to 255 | The exit code of the container. |
| 127 | The container could not be executed, for example because the host directory of a mount does not exist. |
| 134 | The container was aborted by an error, such as an invalid memory access (128 + 6). |
| 137 | The container was killed (128 + 9). |

### `container logs`

Shows the output of a container since it was last started.

Usage: `ocre container logs [options] CONTAINER`

Options:

```
  -f                       Follows the output until the container exits
```

The standard output and the standard error of the container are written to the ones of this command. Only the end of a large output is kept, up to about 1 MB.

This command is not supported in Zephyr, where the output of the containers goes to the console.

### `container ps`

Lists containers in the Ocre context.

Usage: `ocre container ps [CONTAINER]`

When called without arguments, lists all containers. When called with a container ID, shows information for that specific container.

### `container rm`

Removes a non-running, non-paused container from the Ocre context.

Usage: `ocre container rm CONTAINER`

The container must be in STOPPED, CREATED, or ERROR status to be removed.

## Image Management

### `image ls`

Lists images in local storage.

Usage: `ocre image ls [IMAGE]`

When called without arguments, lists all images. When called with an image ID, shows information for that specific image.

### `image pull`

Downloads an image from a remote repository to the local storage.

Usage: `ocre image pull URL [NAME]`

Downloads an image from the specified URL. If no name is provided, the image name is extracted from the URL path. The command will fail if an image with the same name already exists locally.

In Linux, http and https URLs are supported. It uses the certificates of the system, and the proxy from the usual environment variables, such as `https_proxy`. In Zephyr, only http URLs are supported. If NAME is not provided, it will be extracted from the URL path if possible.

### `image rm`

Removes an image from local storage.

Usage: `ocre image rm IMAGE`

Warning: This command does not check if the image is currently in use by containers.

## Volume Management

A volume is a directory managed by Ocre, to keep files that must outlive a container or that more than one container uses. It is created by the first container that mounts it, and it is only removed with `volume rm`:

```sh
ocre run -v my-data:/data image.wasm
```

### `volume ls`

Lists the volumes.

Usage: `ocre volume ls`

### `volume rm`

Removes a volume and all the files in it.

Usage: `ocre volume rm VOLUME`

Warning: This command does not check if the volume is currently in use by containers.

## Shortcuts

The following shortcut commands are available for convenience:

### Container Shortcuts

- `ps` → `container ps` - List containers
- `create` → `container create` - Create a container
- `run` → `container run` - Create and start a container
- `start` → `container start` - Start a container
- `wait` → `container wait` - Wait for a container to exit
- `kill` → `container kill` - Kill a container
- `logs` → `container logs` - Show the output of a container
- `rm` → `container rm` - Remove a container

### Image Shortcuts

- `images` → `image ls` - List images
- `pull` → `image pull` - Pull an image

## ID Validation

Container and image IDs, and the names of volumes, must follow specific naming conventions:

- Valid characters are lowercase alphanumeric [a-z0-9] plus underscore (\_), hyphen (-), and dot (.)
- Cannot start with a dot (.)

## Examples

```sh
# Pull an image
ocre pull http://example.com/hello-world.wasm hello-world.wasm

# List images
ocre images

# Create and run a container
ocre run -d -n mycontainer -e ENV_VAR=value hello-world.wasm

# List containers
ocre ps

# Wait for container to finish
ocre wait mycontainer

# Remove container
ocre rm mycontainer
```
