<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre CLI

The ocre command line interface (CLI) is a powerful tool for interacting with the Ocre runtime. It provides a simple and intuitive way to manage and execute images within the Ocre environment.

It is designed to be familiar with docker command line, however there are some different options and behavior. And all the underlying mechanisms are simpler and different.

On Zephyr, it is a command of the shell in the [firmware](samples/firmware.md) sample. On Linux, there are two programs: [daemonless](programs/daemonless.md), and [daemon](programs/daemon.md), where `ocre` needs the `ocred` daemon to be running. On NuttX, it also needs [its own `ocred`](programs/nuttx.md).

Below is a description of the available commands and options.

## General Commands

### `help`

Display help message and usage information.

Usage: `ocre help`

There is also `ocre container help`, `ocre image help` and `ocre volume help`, for the commands of a group. If the arguments of a command are missing, it shows its own help, for example `ocre run`.

### `version`

Display version information including build details.

Usage: `ocre version`

Displays:

- Ocre version
- Mode: `daemon`, `daemonless` or `firmware`
- Commit ID
- Build information
- Build date

### Global Options

Usage: `ocre [GLOBAL OPTIONS] COMMAND [COMMAND ARGS...]`

The current global options are defined:

```
  -v        Verbose mode
```

The verbose mode writes more to the standard error:

| | What `-v` shows |
|---|---|
| Daemon | The requests to the daemon and its responses. The messages of the runtime engine are in the log of the daemon |
| Daemonless | The messages of Ocre and of the runtime engine, until the container starts |
| Firmware | Only the address of the context. The other messages depend on the [configuration of the logs](https://docs.zephyrproject.org/latest/services/logging/index.html) of Zephyr |
| NuttX | Only the address of the context. The other messages are written by `ocred`, where it was started |

In Linux, there is one more option, which must come before all the others:

- `ocre -H SOCKET_PATH`, in the [daemon](programs/daemon.md), specifies the control socket of the daemon. The `OCRE_SOCKET` environment variable has the same effect.
- `ocre -w WORKDIR`, or the environment variable `OCRE_WORKDIR`, in the [daemonless](programs/daemonless.md#working-directory) program, specifies the working directory.

The daemonless program also has the commands `ocre boot` and `ocre shutdown`, for the [start of the system](programs/daemonless.md#start-at-boot).

## Container Management

### `container create`

Creates a container in the Ocre context.

Usage: `ocre container create [options] IMAGE [ARG...]`

Options:

```
  -d                       Creates a detached container
  -i                       Keeps the input of a detached container open, for 'attach'
  -n CONTAINER_ID          Specifies a container ID
  -r RUNTIME               Specifies the runtime engine to use
  -v VOLUME:MOUNTPOINT[:ro]
                           Adds a volume to be mounted into the container
  -v /ABSPATH:MOUNTPOINT[:ro]
                           Adds a directory or a file to be mounted into the container
  -D PATH=DRIVER[,OPTION[=VALUE]]...
                           Adds a virtual file, served by a driver, to the container
  -k CAPABILITY            Adds a capability to the container
  -e VAR=VALUE             Sets an environment variable in the container
  --rm                     Removes the container when it exits
  --restart POLICY         Starts the container again when it exits: no (default),
                           on-failure[:MAX_RETRIES], always or unless-stopped.
                           Needs '-d', and cannot be used with '--rm'
```

Options '-v', '-D', '-e', and '-k' can be supplied multiple times. [Files](WritingContainers.md#files) has the rules for '-v'. With `:ro`, the container can only read what is mounted. [Virtual files](vfs/README.md) describes the drivers for '-D', and [Mounting](vfs/Mounting.md) how to write this option.

With `--rm`, the container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited.

With `--restart`, the container starts again by itself after it exits. It needs `-d`.

**`--restart` and `--rm` cannot be used together**, because a container cannot be removed and start again when it exits. The command fails, and no container is created. This is the same on Linux, Zephyr and NuttX. Only `--restart no`, which is the default, can be used with `--rm`.

| Policy | The container starts again |
|--------|----------------------------|
| `no` | Never. This is the default |
| `on-failure` | If it failed: the exit code is not 0, it was aborted by an error, or its process crashed |
| `on-failure:MAX_RETRIES` | The same, but not more times than this |
| `always` | Always |
| `unless-stopped` | Always |

The first time, it starts again after 100 ms. Each time, this is twice as long, up to 1 minute. If the container was running for 10 seconds or more, it is 100 ms again.

A container does not start again after `ocre container stop` or `ocre container kill`, until you start it. While it waits to start again, it is shown as `STOPPED`, and all the commands can be used.

Note: Mount destinations must be absolute paths and cannot be '/'. Source paths must also be absolute. Anything else is the name of a [volume](#volume-management), which is created if it does not exist.

On Linux, the user that runs the container must be allowed to read the source, and to enter it. Otherwise the container is not created, and the command tells which user cannot read which directory. This is checked again each time that the container starts. With the daemon of the package, this user is [`ocre`](Packages.md#mount-a-directory). On Zephyr, there are no users.

#### Start at boot

This works in the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs on Linux, in the [firmware](samples/firmware.md#after-a-restart-of-the-device) for Zephyr, and with [`ocred` on NuttX](programs/nuttx.md#after-a-restart).

The policy also decides which containers start when the system starts, in the same way as in Docker. It does not matter if it was shut down, or if it lost its power:

| Policy | The container starts at boot |
|--------|------------------------------|
| `no`, `on-failure` | No, even if it was running |
| `always` | Yes, even if you have stopped it with `ocre container kill` |
| `unless-stopped` | Yes, unless you have stopped it |

A container that was created but never started does not start at boot.

What is left of the last time depends on the program:

| Program | A container that does not start | Logs |
|---------|---------------------------------|------|
| Linux | `STOPPED`, with its last exit code. It is 137 if it was running | They stay, and the new output is added |
| Zephyr and NuttX | `CREATED`, as if it had never been started | They are lost, because they are only in RAM |

In the daemon, this is each time that `ocred` starts. A container that is still running, because only the daemon has crashed, is not touched. In daemonless, a service of the system has to run [`ocre boot`](programs/daemonless.md#start-at-boot).

### `container run`

Creates and starts a container in the Ocre context.

Usage: `ocre container run [options] IMAGE [ARG...]`

Options:

```
  -d                       Creates a detached container
  -i                       Keeps the input of a detached container open, for 'attach'
  -n CONTAINER_ID          Specifies a container ID
  -r RUNTIME               Specifies the runtime engine to use
  -v VOLUME:MOUNTPOINT[:ro]
                           Adds a volume to be mounted into the container
  -v /ABSPATH:MOUNTPOINT[:ro]
                           Adds a directory or a file to be mounted into the container
  -D PATH=DRIVER[,OPTION[=VALUE]]...
                           Adds a virtual file, served by a driver, to the container
  -k CAPABILITY            Adds a capability to the container
  -e VAR=VALUE             Sets an environment variable in the container
  --rm                     Removes the container when it exits
  --restart POLICY         Starts the container again when it exits: no (default),
                           on-failure[:MAX_RETRIES], always or unless-stopped.
                           Needs '-d', and cannot be used with '--rm'
```

Options '-v', '-D', '-e', and '-k' can be supplied multiple times. [Files](WritingContainers.md#files) has the rules for '-v'. With `:ro`, the container can only read what is mounted. [Virtual files](vfs/README.md) describes the drivers for '-D', and [Mounting](vfs/Mounting.md) how to write this option.

With `--rm`, the container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited.

Check [`container create`](#container-create) for the policies of `--restart`.

### `container start`

Starts a container in the Ocre context.

Usage: `ocre container start CONTAINER`

The container must be in CREATED or STOPPED status to be started.

This succeeds as soon as the container is started. If the container cannot be executed after this, for example because the host directory of a mount does not exist, it exits with code 127. Use `container wait` to get it.

### `container stop`

Asks a container to end, and kills it if it takes too long.

Usage: `ocre container stop [-t SECONDS] CONTAINER`

Options:

- `-t SECONDS`: How long to wait before the container is killed. The default is 10 seconds.

The container gets `SIGTERM`, which is emulated, so this works on all the platforms. A program can have a [handler](WritingContainers.md#stop) for it, to save its data and close its connections. Then it ends by itself, and `container wait` prints its exit code. Without a handler, it ends immediately, and `container wait` prints 143.

This returns when the container has ended. As with `container kill`, it does not start again because of its `--restart` policy.

### `container kill`

Kills a container in the Ocre context. It ends immediately, without a chance to save anything. Use [`container stop`](#container-stop) if it should have one.

Usage: `ocre container kill CONTAINER`

The container must be in RUNNING or PAUSED status to be killed, or be about to start again because of its `--restart` policy. It does not start again after this.

This returns when the container has ended, so `ocre container rm` and `ocre container start` work right after it. If this takes too long, press Ctrl-C. This only ends the command, and the container still ends as soon as possible. On Zephyr, this can happen with [AOT images](WritingContainers.md#aot-images).

### `container pause`

Suspends a container that is running, until `container unpause`.

Usage: `ocre container pause CONTAINER`

It keeps its memory and its open files, but does not use the processor. Nobody answers its network connections, so the other side can give up. The clocks continue. It is still possible to kill it.

The program does not notice this. For example, a `read()` that waits does not fail, and also gets what arrived in the meantime. A `sleep()` that is over ends as soon as the container continues. `container stop` also works while it is paused: then the container continues, and gets `SIGTERM`.

On Zephyr and NuttX, there is a limit for [AOT images](WritingContainers.md#aot-images).

### `container unpause`

Continues a container that is paused.

Usage: `ocre container unpause CONTAINER`

### `container wait`

Waits for a container to exit. This also ends if the container is going to start again because of its `--restart` policy.

Usage: `ocre container wait CONTAINER`

Prints how the container ended, once it has finished executing:

| Value | Meaning |
|-------|---------|
| 0 to 255 | The exit code of the container. |
| 127 | The container could not be executed, for example because the host directory of a mount does not exist. |
| 134 | The container was aborted by an error, such as an invalid memory access (128 + 6). |
| 137 | The container was killed (128 + 9). |
| 143 | The container was stopped, and it has no handler for `SIGTERM` (128 + 15). |
| 128 + N | Its process ended because of signal N, which is an error in the runtime engine. For example, 139 is an invalid memory access (128 + 11). Only in the daemon and daemonless programs. |

### `container logs`

Shows the output of a container.

Usage: `ocre container logs [-f] CONTAINER`

Options:

- `-f`: Also shows the new output, until the container stops. It continues if the container starts again because of its `--restart` policy.

These are the last lines that the container wrote since the user last started it, up to a maximum size. The standard output and the standard error are separate, so for example `ocre logs web 2> /dev/null` does not show the errors.

| Program | Where the logs are | Size for each container |
|---------|--------------------|-------------------------|
| Daemon and daemonless | In the [directory of the container](StateInformation.md#containers) | 1 MB. Set it when you [build Ocre](BuildSystemLinux.md#build-time-variables) |
| Firmware on Zephyr | In RAM, so they are lost when the device restarts | 4 KB. Set it in the [configuration](ZephyrConfiguration.md#logs-of-the-containers) |
| NuttX | In RAM, so they are lost when `ocred` ends | 4 KB. Set it in the [configuration](GetStartedNuttx.md#options) |

On Linux, the logs of a detached container also have the errors of the runtime engine, for example why it was aborted. For the other containers, these go to the standard error of `ocre` in daemonless, and to the log of the daemon. If the output of the container was redirected by an application that uses the API, there are no logs.

On Zephyr, press Ctrl-C to stop `-f`. It is not possible with MCUmgr, because there is no keyboard.

### `container attach`

Connects your terminal to a container that is running.

Usage: `ocre container attach [--detach-keys KEYS] CONTAINER`

It shows the new output of the container, and sends what you type to it. To see what the container wrote before, use [`container logs`](#container-logs). It ends when the container stops.

| Keys | What they do |
|------|--------------|
| **Ctrl-X, then D** | Leave, and the container keeps running. D is without Ctrl. [Other keys](#other-keys-to-leave) can be chosen |
| **Ctrl-C** | Kill the container. It does not start again, even with a `--restart` policy |

More than one can be attached at the same time. All of them see the same output, and can type. The container does not wait for them, so if one of them is very slow, it misses a part of the output.

The container only gets the input if it was created with `-d` and `-i`:

```sh
ocre run -d -i -n my_cat cat.wasm
ocre attach my_cat
```

The standard output and the standard error are separate, so for example `ocre attach web 2> errors.txt` works. If the input is not a terminal, it is sent without looking for any special keys.

In the firmware for Zephyr and on NuttX, this works in all the shells at the same time, for example in the console and with telnet. There are some differences:

- On Zephyr, the output and the errors are both written to the shell.
- Who types a line sees it immediately, and the others only see what the container answers.
- A line can have at most 127 characters.
- Ctrl-D does not end the input.
- It is not possible with MCUmgr on Zephyr, because there is no keyboard.

#### Other keys to leave

With `--detach-keys KEYS`, other keys leave the container running. They are separated by commas, and each one is a character, or `ctrl-` and a letter. For example, these are the ones of Docker:

```sh
ocre attach --detach-keys ctrl-p,ctrl-q my_cat
```

They are not the default, because they do not always arrive: inside `docker exec -it`, Docker takes them for itself, and `screen` does not send Ctrl-Q to a serial console.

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

http and https URLs are supported. With https, the certificate of the server and its name are always verified, and there is no option to disable this. Use https if you do not trust the network, because with http anybody in it can change the image.

| | Linux | Firmware on Zephyr | NuttX |
|---|-------|--------------------|-------|
| https | Always | If it is [enabled in the build](ZephyrConfiguration.md#downloads-with-https) | If it is [enabled in the build](GetStartedNuttx.md#downloads-with-https) |
| Trusted certificates | The ones of the system | The ones that were chosen in the build | The same as on Zephyr |
| Expired certificates | Refused | [Accepted by default](ZephyrConfiguration.md#expired-certificates), because most devices do not know the date | [Accepted in our firmware](GetStartedNuttx.md#downloads-with-https), for the same reason |
| Redirections to another URL | At most 10. If the URL has https, never to http | The same | The same |
| Images from a server with https that does not tell the length, which is rare | Refused with HTTP/1, because somebody in the network could have cut them | Refused, for the same reason | Refused, except if the server ends the encryption before it closes the connection |
| Length of the URL of a redirection | No limit | 2048 characters | 2500 characters in our firmware. For your own, [choose it](PlatformNuttx.md#images) |
| Proxy | From the usual environment variables, such as `https_proxy` | Not supported | Not supported |

There is one difference for a URL with http that redirects to https: if this server then redirects back to http, Linux follows it, and the firmware refuses it.

On Linux, set the `SSL_CERT_FILE` environment variable to trust other certificates, for example if your company has its own certificate authority. It is the path of a file in the PEM format, as for the `curl` program:

```sh
SSL_CERT_FILE=/etc/ocre/ca.pem ocre pull https://images.example.com/hello-world.wasm
```

With the [daemon](programs/daemon.md), it is the daemon that downloads the image. So set this variable and the ones of the proxy [for the service](Packages.md#security-of-the-daemon), and not for the `ocre` command.

### `image rm`

Removes an image from local storage.

Usage: `ocre image rm IMAGE`

This is refused if a container uses the image, even if the container is not running, because it could not be started again. Remove the container first.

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

This is refused if a container uses the volume, even if the container is not running. Remove the container first.

## Shortcuts

The following shortcut commands are available for convenience:

### Container Shortcuts

- `ps` → `container ps` - List containers
- `create` → `container create` - Create a container
- `run` → `container run` - Create and start a container
- `start` → `container start` - Start a container
- `wait` → `container wait` - Wait for a container to exit
- `stop` → `container stop` - Ask a container to end
- `kill` → `container kill` - Kill a container
- `pause` → `container pause` - Suspend a container
- `unpause` → `container unpause` - Continue a container that is paused
- `rm` → `container rm` - Remove a container
- `logs` → `container logs` - Show the output of a container
- `attach` → `container attach` - Connect to a container that is running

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
