<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre CLI

`ocre` is the command line of Ocre. It creates, starts and stops containers, and manages their images and volumes.

The commands look like the ones of Docker, but there are fewer options, and everything behind them is simpler. The images are not the same: Ocre cannot run the ones made for Docker.

The commands are the same everywhere, and this page describes them. Each place where `ocre` runs has one more page, with what is only true there:

| Where | Page |
|-------|------|
| Linux, with the `ocred` daemon | [ocre with the daemon](daemon.md), and [ocred](ocred.md) |
| Linux, without a daemon | [ocre without a daemon](daemonless.md) |
| Zephyr and NuttX | [ocre in a firmware](firmware.md) |

On Linux, the packages install these pages as the manual: `man ocre`.

Most commands have a short form, and the documentation normally uses it: `ocre run` is the same as `ocre container run`. [Shortcuts](#shortcuts) has the list.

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
- Mode: `daemon`, `daemonless` or `monolithic`
- Commit ID
- Build information
- Build date

### Global Options

Usage: `ocre [GLOBAL OPTIONS] COMMAND [COMMAND ARGS...]`

This one is everywhere:

```
  -v        Verbose mode
```

The verbose mode writes more to the standard error:

| | What `-v` shows |
|---|---|
| Daemon | The requests to the daemon and its responses. The messages of the runtime engine are in the log of the daemon |
| Daemonless | The messages of Ocre and of the runtime engine, until the container starts |
| Firmware | Nothing more. The messages depend on the [configuration of the logs](https://docs.zephyrproject.org/latest/services/logging/index.html) of Zephyr |
| NuttX | Nothing more. The messages are written by `ocred`, where it was started |

On Linux, each program has one more option, which must come before all the others: `-H SOCKET_PATH` [with the daemon](daemon.md#options), and `-w WORKDIR` [without a daemon](daemonless.md#options).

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

Options '-v', '-D', '-e', and '-k' can be supplied multiple times.

| Option | More about it |
|--------|---------------|
| `-v` | If the source is an absolute path, it is a directory or a file of the host. Anything else is the name of a [volume](#volume-management), which is created if it does not exist. The mount point is an absolute path in the container, and cannot be `/`. With `:ro`, the container can only read what is mounted. [Files](../WritingContainers.md#files) has all the rules |
| `-D` | [Virtual files](../vfs/README.md) describes the drivers, and [Mounting](../vfs/Mounting.md) how to write this option. Some drivers are [experimental](../vfs/README.md#stable-and-experimental) |
| `-k` | `filesystem`, `networking` or `ocre:shared_heap`. [Capabilities](../WritingContainers.md#capabilities) explains them. One that does not exist is ignored without an error |
| `-r` | The default is `wamr/wasip1`, which runs WebAssembly. There are only others if the program has a [custom runtime engine](../CustomRuntime.md) |
| `--rm` | The container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited |

On Linux, the user that runs the container must be allowed to read the source of `-v`, and to enter it. Otherwise the container is not created, and the command tells which user cannot read which directory. This is checked again each time that the container starts. With the daemon of the package, this user is [`ocre`](../Packages.md#mount-a-directory). On Zephyr and NuttX, there are no users.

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

A container does not start again after `ocre container stop` or `ocre container kill`, until you start it. While it waits to start again, it is shown as `EXITED`, and all the commands can be used.

#### Start at boot

This works in the [daemon](../programs/daemon.md) and [daemonless](../programs/daemonless.md) programs on Linux, in the [firmware](../samples/firmware.md#after-a-restart-of-the-device) for Zephyr, and with [`ocred` on NuttX](../programs/nuttx.md#after-a-restart).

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
| Linux | `EXITED` or `STOPPED`, with its last exit code. If it was running when the system lost its power, `EXITED` with 137 | They stay, and the new output is added |
| Zephyr and NuttX | `CREATED`, as if it had never been started | They are lost, because they are only in RAM |

In the daemon, this is each time that `ocred` starts. A container that is still running, because only the daemon has crashed, is not touched. In daemonless, a service of the system has to run [`ocre boot`](../programs/daemonless.md#start-at-boot).

### `container run`

Creates and starts a container in the Ocre context.

Usage: `ocre container run [options] IMAGE [ARG...]`

The options are the same as for [`container create`](#container-create), which also explains the policies of `--restart`.

With `-d`, this prints the ID of the container, and succeeds as soon as the container is started. Without `-d`, it waits until the container has ended, and its [exit status](#exit-status) is the one of the container.

On Linux and NuttX, Ctrl-C kills a container without `-d`, with [limits for telnet on NuttX](../programs/nuttx.md#telnet). If it reads from the terminal, a line that you type before it has ended can still go to it, and not to the shell.

### `container start`

Starts a container in the Ocre context.

Usage: `ocre container start CONTAINER`

The container must be in CREATED, EXITED or STOPPED status to be started.

If the container was created with `-d`, this prints its ID, and succeeds as soon as the container is started. Otherwise it waits until the container has ended, and its [exit status](#exit-status) is the one of the container.

If the container cannot be executed after it is started, for example because the host directory of a mount does not exist, it exits with code 127. For a container with `-d`, use `container wait` to get it.

### `container stop`

Asks a container to end, and kills it if it takes too long.

Usage: `ocre container stop [-t SECONDS] CONTAINER`

Options:

- `-t SECONDS`: How long to wait before the container is killed. The default is 10 seconds.

The container gets `SIGTERM`, which is emulated, so this works on all the platforms. A program can have a [handler](../WritingContainers.md#stop) for it, to save its data and close its connections. Then it ends by itself, and `container wait` prints its exit code. Without a handler, it ends immediately, and `container wait` prints 143.

This returns when the container has ended. As with `container kill`, it does not start again because of its `--restart` policy.

### `container kill`

Kills a container in the Ocre context. It ends immediately, without a chance to save anything. Use [`container stop`](#container-stop) if it should have one.

Usage: `ocre container kill CONTAINER`

The container must be in RUNNING or PAUSED status to be killed, or be about to start again because of its `--restart` policy. It does not start again after this.

This returns when the container has ended, so `ocre container rm` and `ocre container start` work right after it. If this takes too long, press Ctrl-C. This only ends the command, and the container still ends as soon as possible. On Zephyr, this can happen with [AOT images](../WritingContainers.md#aot-images).

### `container pause`

Suspends a container that is running, until `container unpause`.

Usage: `ocre container pause CONTAINER`

It keeps its memory and its open files, but does not use the processor. Nobody answers its network connections, so the other side can give up. The clocks continue. It is still possible to kill it.

The program does not notice this. For example, a `read()` that waits does not fail, and also gets what arrived in the meantime. A `sleep()` that is over ends as soon as the container continues. `container stop` also works while it is paused: then the container continues, and gets `SIGTERM`.

On Zephyr and NuttX, there is a limit for [AOT images](../WritingContainers.md#aot-images).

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
| Daemon and daemonless | In the [directory of the container](../StateInformation.md#containers) | 1 MB. Set it when you [build Ocre](../BuildSystemLinux.md#build-time-variables) |
| Firmware on Zephyr | In RAM, so they are lost when the device restarts | 4 KB. Set it in the [configuration](../ZephyrConfiguration.md#logs-of-the-containers) |
| NuttX | In RAM, so they are lost when `ocred` ends | 4 KB. Set it in the [configuration](../GetStartedNuttx.md#options) |

On Linux, the logs of a detached container also have the errors of the runtime engine, for example why it was aborted. For the other containers, these go to the standard error of `ocre` in daemonless, and to the log of the daemon. If the output of the container was redirected by an application that uses the API, there are no logs.

Press Ctrl-C to stop `-f`. This only ends the command, and the container keeps running. It is not possible [with telnet on NuttX](../programs/nuttx.md#telnet), and with MCUmgr on Zephyr, because there is no keyboard.

### `container attach`

Connects your terminal to a container that is running or paused.

Usage: `ocre container attach [--detach-keys KEYS] CONTAINER`

It shows the new output of the container, and sends what you type to it. To see what the container wrote before, use [`container logs`](#container-logs). It ends when the container stops. If the container is paused, there is no new output until `container unpause`, but the keys below still work.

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
- After Ctrl-D at the start of a line, the container finds the end of its input, as on Linux. But there, it can read again after this. Here, the end is for the complete run of the container, for everybody who is attached.
- It is not possible with MCUmgr on Zephyr, because there is no keyboard.

#### Other keys to leave

With `--detach-keys KEYS`, other keys leave the container running. They are separated by commas, and each one is a character, or `ctrl-` and a letter. For example, these are the ones of Docker:

```sh
ocre attach --detach-keys ctrl-p,ctrl-q my_cat
```

They are not the default, because they do not always arrive: inside `docker exec -it`, Docker takes them for itself, and `screen` does not send Ctrl-Q to a serial console.

### `container ps`

Lists containers in the Ocre context.

Usage: `ocre container ps [--porcelain] [CONTAINER]`

When called without arguments, lists all containers. When called with a container ID, shows information for that specific container.

In a script, use [`--porcelain`](#output-for-programs).

### `container rm`

Removes a non-running, non-paused container from the Ocre context.

Usage: `ocre container rm CONTAINER`

The container must be in EXITED, STOPPED, CREATED, or ERROR status to be removed.

## Image Management

### `image ls`

Lists images in local storage.

Usage: `ocre image ls [--porcelain] [IMAGE]`

When called without arguments, lists all images. When called with an image ID, shows information for that specific image.

In a script, use [`--porcelain`](#output-for-programs).

### `image pull`

Downloads an image from a remote repository to the local storage.

Usage: `ocre image pull URL [NAME]`

Downloads an image from the specified URL. If no name is provided, the image name is extracted from the URL path. The command will fail if an image with the same name already exists locally.

http and https URLs are supported. With https, the certificate of the server and its name are always verified, and there is no option to disable this. Use https if you do not trust the network, because with http anybody in it can change the image.

- A redirection to another URL is followed, at most 10 times. If the URL has https, it never goes to http.
- An image is refused if the server uses https and does not tell the length of the image, which is rare. Otherwise somebody in the network could cut the image. On Linux, this is only a problem with HTTP/1.
- The download can take as long as it needs. It fails if the server sends nothing, or less than one byte per second, for 60 seconds.

On Linux:

- https is always available, and the trusted certificates are the ones of the system. A certificate that has expired is refused.
- The proxy comes from the usual environment variables, such as `https_proxy`.

In a firmware, https and the certificates are chosen in the build, and there are some limits: check [downloads in a firmware](firmware.md#downloads).

On Linux, set the `SSL_CERT_FILE` environment variable to trust other certificates, for example if your company has its own certificate authority. It is the path of a file in the PEM format, as for the `curl` program:

```sh
SSL_CERT_FILE=/etc/ocre/ca.pem ocre pull https://images.example.com/hello-world.wasm
```

With the [daemon](../programs/daemon.md), it is the daemon that downloads the image. So set this variable and the ones of the proxy [for the service](../Packages.md#security-of-the-daemon), and not for the `ocre` command.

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

Usage: `ocre volume ls [--porcelain]`

In a script, use [`--porcelain`](#output-for-programs).

### `volume rm`

Removes a volume and all the files in it.

Usage: `ocre volume rm VOLUME`

This is refused if a container uses the volume, even if the container is not running. Remove the container first.

## Output for programs

What `ps`, `image ls` and `volume ls` print is for people, and it can change in any version. With `--porcelain`, the output is for a script or another program, and it stays the same. The option comes directly after the command:

```sh
ocre ps --porcelain | while IFS="$(printf '\t')" read -r id status image detached rest; do
    echo "$id is $status"
done
```

There is one line for each entry, and no header. Without any entry, there is no output. The fields have one tab between them:

| Command | Fields |
|---------|--------|
| `ocre ps --porcelain [CONTAINER]` | ID, status, image, and 1 if it is detached or 0 if not |
| `ocre image ls --porcelain [IMAGE]` | Name, size in bytes, SHA-256. The last one is empty if the image is empty |
| `ocre volume ls --porcelain` | Name |

The status is `CREATED`, `RUNNING`, `PAUSED`, `EXITED`, `STOPPED` or `ERROR`. It is `EXITED` if the container ended by itself, and `STOPPED` after `ocre stop` or `ocre kill`.

A new version can add fields at the end of a line, and other words for the status. So ignore the fields that you do not know. The order of the lines has no meaning. If the command fails, its [exit status](#exit-status) is not 0, and the message is in the standard error.

## Errors

If a command fails, it writes one line with what it could not do and the reason to the standard error. The text is the same in all the programs:

```
Failed to start container: Container 'web' is already running
```

A script must not look at this text, because it can change in any version. The [exit status](#exit-status) tells if the command failed. If the arguments of a command are wrong, there can be more lines, with its usage.

On Linux [without a daemon](daemonless.md), a problem of the system, such as a full disk, can also be in the line before it, with more details for a developer.

## Exit status

What a command returns to the shell, for example in `$?`, or in `retval` in the shell of Zephyr. It is the same in all the programs: with the daemon, without it, on NuttX and in a firmware for Zephyr. There is only [one difference](#if-ocre-cannot-work). The numbers are the ones of other container engines.

| Value | Meaning |
|-------|---------|
| 0 | The command succeeded. |
| 1 | The command failed. |
| 125 | Only `run` and `start`: the container did not start. For example an option is wrong, there is no such image or container, or the container cannot be created. |
| 130 | The user ended the command with Ctrl-C, on Linux. On NuttX, this is 1. |

`run` and `start` wait for a container that is not detached (without `-d`). Then they return how the container ended, with the same numbers as [`container wait`](#container-wait) prints:

| Value | Meaning |
|-------|---------|
| 0 to 255 | The exit code of the container. |
| 127 | The container could not be executed. |
| 134 | The container was aborted by an error. |
| 137 | The container was killed. |
| 143 | The container was stopped, and it has no handler for `SIGTERM`. |
| Another one above 128 | On Linux, the system ended the process of the container with a signal: 128 + the number of the signal. |

A container can return any number, also 1, 125 or 130. If a script must be sure, it can create the container with `-d` and use `container wait`.

For a detached container, `run` and `start` return 0 when the container has started. `container wait` returns 0 when it could print how the container ended.

```sh
ocre run --rm image.wasm && echo "the program succeeded"
```

### If `ocre` cannot work

If `ocre` cannot connect to its daemon, or cannot use its working directory, all the commands fail. For `run` and `start`, the number depends on the program:

| Program | `run` and `start` | The other commands |
|---------|-------------------|--------------------|
| With the daemon, on Linux | 125 | 1 |
| Without a daemon | 1 | 1 |
| On NuttX, also if there are [too many commands](../programs/nuttx.md) at the same time | 1 | 1 |

The same happens if the daemon crashes or is killed while `run` or `start` waits for the container. Then the container had already started.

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
- Cannot start with a dot (.) or with a hyphen (-), which would look like an option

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
