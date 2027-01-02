<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocre

`ocre` is the command line of Ocre. It creates, starts and stops containers, and manages their images and volumes. This page has all its commands and options. On Linux, it is also the manual of the packages: `man ocre`.

<!-- only: website -->

The commands are the same everywhere. If something only exists in one of the modes of Ocre, or on one system, it begins with this, such as "Only daemonless.":

| Mode | Where |
|------|-------|
| [Daemon](../modes/daemon.md): `ocre` sends requests to [`ocred`](ocred.md) | Linux |
| [Daemonless](../modes/daemonless.md): `ocre` does the work itself | Linux |
| [Monolithic](../modes/monolithic.md): `ocre` and the containers are in one program | [NuttX](../modes/monolithic.md#on-nuttx) and [Zephyr](../modes/monolithic.md#on-zephyr) |

<!-- end -->

## Synopsis

Daemon: <!-- only: website -->

<!-- only: daemon -->

```
ocre [-H ADDRESS] [-K KEY_FILE] [--allow-tcp-without-key] [-v] COMMAND [ARG...]
```

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

```
ocre [-w WORKDIR] [--only-signed-images] [-v] COMMAND [ARG...]
```

<!-- end -->

NuttX and Zephyr: <!-- only: website -->

<!-- only: nuttx, zephyr -->

```
ocre [-v] COMMAND [ARG...]
```

<!-- end -->

## Description

`ocre` runs containers. The commands and the format of the images are the ones of Docker and Podman, but there are fewer options, and the program in an image is a WebAssembly file. [Differences from Docker and Podman](../DifferencesFromDocker.md) has the complete list.

## Commands

| Command | Short form | What it does |
|---------|------------|--------------|
| [`ocre container create`](#ocre-container-create) | `ocre create` | Creates a container, and does not start it |
| [`ocre container run`](#ocre-container-run) | `ocre run` | Creates a container and starts it |
| [`ocre container start`](#ocre-container-start) | `ocre start` | Starts a container that exists |
| [`ocre container stop`](#ocre-container-stop) | `ocre stop` | Asks a container to end |
| [`ocre container kill`](#ocre-container-kill) | `ocre kill` | Ends a container immediately |
| [`ocre container pause`](#ocre-container-pause) | `ocre pause` | Suspends a container |
| [`ocre container unpause`](#ocre-container-unpause) | `ocre unpause` | Continues it |
| [`ocre container wait`](#ocre-container-wait) | `ocre wait` | Waits until a container has ended, and prints its exit code |
| [`ocre container logs`](#ocre-container-logs) | `ocre logs` | Shows the output of a container |
| [`ocre container attach`](#ocre-container-attach) | `ocre attach` | Connects the terminal to a container |
| [`ocre container ps`](#ocre-container-ps) | `ocre ps` | Lists the containers |
| [`ocre container rm`](#ocre-container-rm) | `ocre rm` | Removes a container |
| [`ocre image ls`](#ocre-image-ls) | `ocre images` | Lists the images |
| [`ocre image pull`](#ocre-image-pull) | `ocre pull` | Downloads an image from a registry |
| [`ocre image load`](#ocre-image-load) | `ocre load` | Loads an image from a file or a URL |
| [`ocre image save`](#ocre-image-save) | `ocre save` | Saves an image to a file |
| [`ocre image inspect`](#ocre-image-inspect) | | Shows what an image is, and what it needs |
| [`ocre image tag`](#ocre-image-tag) | | Gives an image another name, such as a short one |
| [`ocre image rm`](#ocre-image-rm) | | Removes an image |
| [`ocre image prune`](#ocre-image-prune) | | Removes the images that nobody uses |
| [`ocre login`](#ocre-login) | | Saves the password for a registry |
| [`ocre logout`](#ocre-logout) | | Removes it |
| [`ocre volume ls`](#ocre-volume-ls) | | Lists the volumes |
| [`ocre volume rm`](#ocre-volume-rm) | | Removes a volume |
| [`ocre boot`](#ocre-boot) | | For the service of the system: starts the containers <!-- only: daemonless --> |
| [`ocre shutdown`](#ocre-shutdown) | | For the service of the system: stops the containers <!-- only: daemonless --> |
| [`ocre version`](#ocre-version) | | Shows the version |
| [`ocre help`](#ocre-help) | | Shows all the commands |

The documentation normally uses the short form. Both are the same.

Images are built and pushed with another program, [`ocre-image`](ocre-image.md).

## Users and permissions

Daemon: <!-- only: website -->

<!-- only: daemon -->

- Only root and the members of the group `ocre` can use the daemon that is a service of the system. To join the group, run `sudo usermod -aG ocre "$USER"`, and log in again.
- The containers run as the user `ocre`, and not as the one who types the command. So the directories and files of `-v` are the ones that this user can read. [Mount a directory](../Packages.md#mount-a-directory) has the solutions.
- Do not use `sudo` for the commands.

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

- The containers run as the user who starts them. So the directories and files of `-v` are the ones that this user can read.
- Each user has a different working directory, also root. So `sudo ocre` shows the containers of root, and not the ones of whoever types it. Do not use `sudo` for your own containers.

<!-- end -->

On NuttX and Zephyr, there are no users. Everybody who can use a shell of the device can control all the containers. <!-- only: nuttx, zephyr -->

## Options

These come before the command.<!-- only: daemon --> `-v` must be the last one.<!-- end --><!-- only: daemonless --> `-w` must be the first one, and `-v` the last one.<!-- end -->

- `ocre -H ADDRESS`:<!-- only: website --> Only the daemon.<!-- end --> Where the daemon listens: `unix://PATH`, only the path, or `tcp://HOST:PORT`. The default is `/run/ocre/ocre.sock`. [Remote control](../RemoteControl.md) explains the last one. <!-- only: daemon -->
- `ocre -K KEY_FILE`:<!-- only: website --> Only the daemon.<!-- end --> The file with your [key](../RemoteControl.md#with-a-key) for a `tcp://` address. <!-- only: daemon -->
- `ocre --allow-tcp-without-key`:<!-- only: website --> Only the daemon.<!-- end --> Everybody in the network between you and the daemon can read and change what you send and get. Without this option, `ocre` only uses `tcp://` for `localhost`, `[::1]` and every address `127.x.x.x`. <!-- only: daemon -->
- `ocre -w WORKDIR`:<!-- only: website --> Only daemonless.<!-- end --> The working directory, with the images, the containers and the volumes. Without it, the environment variable `OCRE_WORKDIR` is used, and then the [default](#files). <!-- only: daemonless -->
- `ocre --only-signed-images`:<!-- only: website --> Only daemonless.<!-- end --> Only accepts images that a [trusted key](../SignedImages.md#trust-a-key) has signed. Without a valid key, it refuses all of them. For a daemon, this is an option of `ocred`. <!-- only: daemonless -->
- `ocre -v`: Writes more to the standard error.<!-- only: daemon --> With the daemon, these are the requests to it, and its responses. The messages of the runtime engine are in the log of the daemon.<!-- end --><!-- only: daemonless --> Without a daemon, these are the messages of Ocre and of the runtime engine, until the container starts.<!-- end --><!-- only: nuttx, zephyr --> On NuttX and Zephyr, it shows nothing more: the messages are where `ocred` was started, or in the log of Zephyr.<!-- end -->

## General commands

### ocre help

Shows all the commands.

Usage: `ocre help`

There is also `ocre container help`, `ocre image help` and `ocre volume help`, for the commands of a group. If the arguments of a command are missing, it shows its own help, for example `ocre run`.

### ocre version

Shows the version of Ocre, and how it was built.

Usage: `ocre version`

It prints:

- Ocre version
- Mode: <!-- only: daemon -->`daemon`<!-- end --><!-- only: website -->, <!-- end --><!-- only: daemonless -->`daemonless`<!-- end --><!-- only: website --> or <!-- end --><!-- only: nuttx, zephyr -->`monolithic`<!-- end -->
- Commit ID
- Build information
- Build date

## Containers

### ocre container create

Creates a container in the Ocre context.

Usage: `ocre container create [options] IMAGE [ARG...]`

Options:

```
  -d                       Creates a detached container
  -i                       Keeps the input of a detached container open, for 'attach'
  -n CONTAINER_ID          Specifies a container ID
  -r RUNTIME               Specifies the runtime engine to use
  --entrypoint PROGRAM     Runs another program of the image
  -v VOLUME:MOUNTPOINT[:ro]
                           Adds a volume to be mounted into the container
  -v /ABSPATH:MOUNTPOINT[:ro]
                           Adds a directory or a file to be mounted into the container
  -D PATH=DRIVER[,OPTION[=VALUE]]...
                           Adds a virtual file, served by a driver, to the container
  -k CAPABILITY            Adds a capability to the container
  -e VAR[=VALUE]           Sets an environment variable in the container
  --rm                     Removes the container when it exits
  --restart POLICY         Starts the container again when it exits: no (default),
                           on-failure[:MAX_RETRIES], always or unless-stopped.
                           Needs '-d', and cannot be used with '--rm'
  --no-need NAME           Ignores something that the image needs, or 'all'
  --pull POLICY            Downloads the image: missing (default), always or never
```

Options '-v', '-D', '-e', '-k', and '--no-need' can be supplied multiple times.

`IMAGE` is the [name of an image](../Images.md#names), such as `ghcr.io/user/hello:1.0`, or its digest. If it is not here, it is [downloaded](../Images.md#download-an-image). `ARG` replaces the default arguments of the image. If the image has [only `CMD`](../../containers/ImageFormat.md#entrypoint-and-cmd), the first `ARG` is the program, as in Docker.

| Option | More about it |
|--------|---------------|
| `-v` | If the source is an absolute path, it is a directory or a file of the host. Anything else is the name of a [volume](#volumes), which is created if it does not exist. The mount point is an absolute path in the container, and cannot be `/`. With `:ro`, the container can only read what is mounted. [Files](../../containers/WritingContainers.md#files) has all the rules |
| `-D` | [Using virtual files](../vfs/README.md) describes the drivers, and [Mounting](../vfs/Mounting.md) how to write this option. Some drivers are [experimental](../vfs/README.md#stable-and-experimental) |
| `-k` | `filesystem`, `networking` or `ocre:shared_heap`. [Capabilities](../../containers/WritingContainers.md#capabilities) explains them. The container is not created with `ocre:api`, which older versions had: [use virtual files](../../containers/FromOcreApi.md) instead.<!-- only: nuttx, zephyr --> It is also not created with `ocre:shared_heap`, if the build does not have it.<!-- end --> Any other one that does not exist is ignored without an error |
| `-e` | It replaces a variable of the image with the same name. Without `=VALUE`, the container gets the value that the variable has for the command itself, also if the command controls another device. If it is not set there, the container does not have it, even if the image sets it |
| `-r` | Without it, Ocre [chooses the runtime engine](../../containers/ImageFormat.md#the-runtime-engine) for the image. The built-in one is `wamr/wasip1`, which runs WebAssembly. There are only others if the program has a [custom runtime engine](../../building/application/CustomRuntime.md) |
| `--entrypoint` | The path of the program in the image, such as `/other.wasm`. It replaces `ENTRYPOINT`, and then the default arguments of the image are not used either. Its own arguments come after the name of the image. [The program and its arguments](../../containers/ImageFormat.md#entrypoint-and-cmd) has examples |
| `--rm` | The container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited |
| `--no-need` | Ocre does not check this [need](../Images.md#what-an-image-needs) of the image, and does not mount anything for it by itself. `ocre image inspect` shows the names |
| `--pull` | `missing` downloads the image if it is not here, `always` asks the registry each time, and `never` does not download anything. An image with a [local name](../Images.md#full-names-and-local-names) is never downloaded, unless there is a [default registry](../Images.md#a-default-registry) and no image here has exactly this name |

On Linux, the user that runs the container must be allowed to read the source of `-v`, and to enter it. Otherwise the container is not created, and the command tells which user cannot read which directory. This is checked again each time that the container starts. <!-- only: daemon -->With the daemon of the package, this user is [`ocre`](../Packages.md#mount-a-directory).<!-- end -->

If the container cannot be created, the command prints `Failed to create container`, and [the reason](#if-a-command-fails). If the reason is the image, [this list](../Images.md#if-an-image-is-refused) says what to do.

Only `--restart no` can be used with `--rm`, because a container cannot be removed and start again when it exits.

| Policy | The container starts again |
|--------|----------------------------|
| `no` | Never. This is the default |
| `on-failure` | If it failed: the exit code is not 0, it was aborted by an error, or its process crashed |
| `on-failure:MAX_RETRIES` | The same, but not more times than this. With 0, there is no limit |
| `always` | Always |
| `unless-stopped` | Always |

The first time, it starts again after 100 ms. Each time, this is twice as long, up to 1 minute. If the container was running for 10 seconds or more, it is 100 ms again.

A container does not start again after `ocre container stop` or `ocre container kill`, until you start it. While it waits to start again, it is shown as `EXITED`, and all the commands can be used.

#### Start at boot

The policy also decides which containers start when the system starts, in the same way as in Docker. It does not matter if it was shut down, or if it lost its power:

| Policy | The container starts at boot |
|--------|------------------------------|
| `no`, `on-failure` | No, even if it was running |
| `always` | Yes, even if you have stopped it with `ocre container kill` |
| `unless-stopped` | Yes, unless you have stopped it |

A container that was created but never started does not start at boot.

The other containers do not start. On Linux, they are still `EXITED` or `STOPPED`, with their last exit code. If one was running when the system lost its power, it is `EXITED` with 137. The logs stay, and the new output is added to them.

On NuttX and Zephyr, they are `CREATED`, as if they had never been started. The logs and the exit codes are lost, because they are only in RAM. If you stop or kill a container before it was its turn to start, it does not start. <!-- only: nuttx, zephyr -->

With the daemon, this happens each time that `ocred` starts. A container that is still running, because only the daemon has crashed, is not touched. <!-- only: daemon -->

On NuttX, it also happens each time that `ocred` starts, and not only after a restart of the device. <!-- only: nuttx -->

Without a daemon, a service of the system has to run [`ocre boot`](#ocre-boot). <!-- only: daemonless -->

### ocre container run

Creates and starts a container in the Ocre context.

Usage: `ocre container run [options] IMAGE [ARG...]`

The options are the same as for [`container create`](#ocre-container-create), which also explains the policies of `--restart`.

With `-d`, this prints the ID of the container, and succeeds as soon as the container is started. Without `-d`, it waits until the container has ended, and its [exit status](#exit-status) is the one of the container.

A container without `-d` reads what you type. Ctrl-C kills it, and Ctrl-D at the start of a line ends its input. Wait for the prompt before you type the next command: until the container has ended, it can still get the line.<!-- only: zephyr --> On Zephyr, there are [some differences](../modes/monolithic.md#input-and-output).<!-- end -->

### ocre container start

Starts a container in the Ocre context.

Usage: `ocre container start CONTAINER`

The container must be in CREATED, EXITED or STOPPED status to be started.

If the container was created with `-d`, this prints its ID, and succeeds as soon as the container is started. Otherwise it waits until the container has ended, and its [exit status](#exit-status) is the one of the container.

If the container cannot be executed after it is started, for example because the host directory of a mount does not exist, it exits with code 127. For a container with `-d`, use `container wait` to get it.

### ocre container stop

Asks a container to end, and kills it if it takes too long.

Usage: `ocre container stop [-t SECONDS] CONTAINER`

Options:

- `-t SECONDS`: How long to wait before the container is killed. The default is 10 seconds.

The container gets an emulated `SIGTERM`. A program can have a [handler](../../containers/WritingContainers.md#stop) for it, to save its data and close its connections. Then it ends by itself, and `container wait` prints its exit code. Without a handler, it ends immediately, and `container wait` prints 143.

The command returns 0 when the container has ended. If somebody else starts the container again in the meantime, the new run is not killed. If the connection to the daemon or to the device is lost, the command fails, and the container possibly still runs.

The program gets the signal only once, also if somebody else stops the container at the same time. If the container is paused, it continues, so that it can end. As with `container kill`, it does not start again because of its `--restart` policy.

### ocre container kill

Kills a container in the Ocre context. It ends immediately, without a chance to save anything. Use [`container stop`](#ocre-container-stop) if it should have one.

Usage: `ocre container kill CONTAINER`

The container must be in RUNNING or PAUSED status to be killed, or be about to start again because of its `--restart` policy. It does not start again after this.

This returns when the container has ended, so `ocre container rm` and `ocre container start` work right after it. If this takes too long, press Ctrl-C. This only ends the command, and the container still ends as soon as possible.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, this can happen with [AOT images](../../containers/WritingContainers.md#aot-images). The command gives up by itself after 10 seconds, and fails.<!-- end -->

### ocre container pause

Suspends a container that is running, until `container unpause`.

Usage: `ocre container pause CONTAINER`

It keeps its memory and its open files, but does not use the processor. Nobody answers its network connections, so the other side can give up. The clocks continue. It is still possible to kill it.

The program does not notice this. For example, a `read()` that waits does not fail, and also gets what arrived in the meantime. A `sleep()` that is over ends as soon as the container continues. `container stop` also works while it is paused: then the container continues, and gets `SIGTERM`.

On NuttX and Zephyr, there is a limit for [AOT images](../../containers/WritingContainers.md#aot-images). <!-- only: nuttx, zephyr -->

### ocre container unpause

Continues a container that is paused.

Usage: `ocre container unpause CONTAINER`

### ocre container wait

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
| 128 + N | Its process ended because of signal N, which is an error in the runtime engine. For example, 139 is an invalid memory access (128 + 11).<!-- only: website --> Only on Linux.<!-- end --> |

Press Ctrl-C to stop waiting. The container keeps running.

### ocre container logs

Shows the output of a container.

Usage: `ocre container logs [-f] CONTAINER`

Options:

- `-f`: Also shows the new output, until the container stops. It continues if the container starts again because of its `--restart` policy. Without this option, the command only shows what is there when it begins.

These are the last lines that the container wrote since the user last started it, up to a maximum size. The standard output and the standard error are separate, so for example `ocre logs web 2> /dev/null` does not show the errors. On Linux, the order between the two is not exact: lines that were written to both at nearly the same time can be in another order, here and on the terminal.

On Linux, the logs are in the [directory of the container](../../how-it-works/StateInformation.md#containers), with up to 1 MB for each one. This can be changed when [Ocre is built](../../building/Linux.md#build-time-variables).

On NuttX and Zephyr, they are in RAM, with 4 KB for each container by default. They are lost when `ocred` ends or the device restarts. The size is an option of the configuration, for [NuttX](../../building/application/NuttxConfiguration.md#logs-of-the-containers) and for [Zephyr](../../building/application/ZephyrConfiguration.md#logs-of-the-containers). <!-- only: nuttx, zephyr -->

On Linux, the logs of a detached container also have the errors of the runtime engine, for example why it was aborted. For the other containers, these go to<!-- only: daemon --> the log of the daemon<!-- end --><!-- only: website --> or, without a daemon, to<!-- end --><!-- only: daemonless --> the standard error of `ocre`<!-- end -->. If the output of the container was redirected by an application that uses the API, there are no logs.

Press Ctrl-C to stop `-f`. This only ends the command, and the container keeps running.<!-- only: zephyr --> With MCUmgr on Zephyr there is no keyboard, so `-f` is not possible.<!-- end -->

### ocre container attach

Connects your terminal to a container that is running or paused.

Usage: `ocre container attach [--detach-keys KEYS] CONTAINER`

It shows the new output of the container, and sends what you type to it. To see what the container wrote before, use [`container logs`](#ocre-container-logs). It ends when the container stops. If the container is paused, there is no new output until `container unpause`, but the keys below still work.

| Keys | What they do |
|------|--------------|
| **Ctrl-X, then D** | Leave, and the container keeps running. D is without Ctrl. [Other keys](#other-keys-to-leave) can be chosen |
| **Ctrl-C** | Kill the container. It does not start again, even with a `--restart` policy |
| **Ctrl-D** | At the start of a line, end the input of the container. What happens then depends on its program. Many of them end, such as `cat` |

More than one can be attached at the same time, on Linux at most 16 for each container. All of them see the same output, and can type. The container does not wait for them, so if one of them is very slow, it misses a part of the output.

The container only gets the input if it was created with `-d` and `-i`:

```sh
ocre run -d -i -n my_cat cat
ocre attach my_cat
```

The standard output and the standard error are separate, so for example `ocre attach web 2> errors.txt` works. If the input is not a terminal, the container gets all of it as it is, without any special keys. At the end of a file or a pipe, `ocre attach` does not end: it shows the output until the container ends. On Linux, the output then also shows the input, as a terminal does. If the container does not read, the keys to leave and Ctrl-C still work, but only the first 64 KB or more that you type are kept for it on Linux.

<!-- only: nuttx, zephyr -->

There are some differences on NuttX and Zephyr:

- Whoever types a line sees it immediately, and the others only see what the container answers.
- A line can have at most 127 characters.
- If the input is not a terminal, the output only has what the container writes, and not what was sent.
- If the container does not read, much less is kept for it than on Linux: about 1000 characters on Zephyr. What you type after them has to wait, also the keys to leave and Ctrl-C. If the container reads nothing for one second, the other keys are lost, and these work.
- If two users type at the same time, their lines do not get mixed.
- After Ctrl-D, the container cannot read anything more until it starts again, also if somebody else is attached. On Linux, it can read again after it.
- On Zephyr, the output and the errors are both written to the shell.
- It is not possible with MCUmgr on Zephyr, because there is no keyboard.

<!-- end -->

#### Other keys to leave

With `--detach-keys KEYS`, other keys leave the container running. They are separated by commas, and each one is a character, or `ctrl-` and a letter. For example, these are the ones of Docker:

```sh
ocre attach --detach-keys ctrl-p,ctrl-q my_cat
```

They are not the default, because they do not always arrive: inside `docker exec -it`, Docker takes them for itself, and `screen` does not send Ctrl-Q to a serial console.

### ocre container ps

Lists containers in the Ocre context.

Usage: `ocre container ps [-a] [--porcelain] [CONTAINER]`

When called without arguments, lists all containers, also the ones that do not run. When called with a container ID, shows information for that specific container.

Options:

- `-a`, `--all`: Changes nothing. It is only here because Docker and Podman need it to list all containers.

The status is one of these:

| Status | What it means |
|--------|---------------|
| `CREATED` | It was never started.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, also if it does not run after a restart<!-- end --> |
| `RUNNING` | It is running |
| `PAUSED` | It is suspended by [`container pause`](#ocre-container-pause) |
| `EXITED` | It has ended by itself, also because of an error |
| `STOPPED` | It has ended because of [`container stop`](#ocre-container-stop), [`container kill`](#ocre-container-kill) or Ctrl-C, or on Linux because <!-- only: daemon -->the daemon or <!-- end -->the system was stopped |
| `ERROR` | It cannot be used, for example because the new version of Ocre does not have an option that it needs. Then it can only be removed.<!-- only: daemon, daemonless --> If `ocre container rm` says `Failed to open container`, Ocre cannot read its files, for example because of their permissions. Until this is corrected, no command removes the images and the volumes that it could use<!-- end --> |

`EXITED` and `STOPPED` stay until the next start. [`container wait`](#ocre-container-wait) prints the exit code.

In a script, use [`--porcelain`](#output-for-programs).

### ocre container rm

Removes a non-running, non-paused container from the Ocre context.

Usage: `ocre container rm CONTAINER`

The container must be in EXITED, STOPPED, CREATED or ERROR status to be removed.

## Images

An image has a WebAssembly program, its other files, and its settings. [Images](../Images.md) explains their names, what they need, and what to do if one is refused. In these commands, `IMAGE` can be a name, or the digest of an image that is here: `sha256:` and at least the first 12 digits.

### ocre image ls

Lists the images in the local storage.

Usage: `ocre image ls [-q] [--digests] [--porcelain] [IMAGE]`

Options:

- `-q`: Only prints the names, one in each line. For an image without a name, this is its digest.
- `--digests`: Shows the complete digests, and not only the first 12 digits.

When called without arguments, lists all images. When called with an image, shows information for that specific image. The columns are:

| Column | What it is |
|--------|------------|
| `NAME` | The name with the tag. If an image has several names, there is a line for each one. `<none>` is an old version that has lost its name |
| `DIGEST` | The digest of the image |
| `PLATFORM` | The [platform](../../containers/ImageFormat.md#platform) of the program that is here |
| `SIZE` | What its layers need in the storage. A layer that several images have counts for each of them |
| `CREATED` | The date in the image, or `-` if it has none |

Images of an older version of Ocre are at the end, in a list of their own. They cannot be used, only removed with [`ocre image rm`](#ocre-image-rm).

In a script, use [`--porcelain`](#output-for-programs). It is not possible together with the other options.

### ocre image pull

Downloads an image from a registry to the local storage, and prints its digest.

Usage: `ocre image pull [--plain-http] [--platform PLATFORM] NAME`

Options:

- `--plain-http`: Uses http and not https. Without it, only `localhost`, `[::1]` and the addresses that begin with `127.` use http.
- `--platform PLATFORM`: Downloads the program for another platform, such as `wasip1/arm/v8m`, to save it for another device. If the image is already here with another program, this is refused: remove the image first.

The name must be a [full name](../Images.md#full-names-and-local-names), such as `ghcr.io/user/hello:1.0`, except if there is a [default registry](../Images.md#a-default-registry). If the image is already here, this only checks if the tag has moved, and downloads what is new. [Download an image](../Images.md#download-an-image) explains what happens with the old version, and with the space.

With https, the certificate of the server and its name are always verified, and there is no option to disable this. Use https if you do not trust the network, because with http anybody in it can change the image.

- The registry can send a warning to the user, for example that an image is old. The command prints it: each text once, and at most 8.
- A redirection to another server is followed, at most 10 times. If the first server has https, it never goes to http.
- The download can take as long as it needs. It fails if the server sends nothing, or less than one byte per second, for 60 seconds. It is not tried again after this.
- If the connection is lost, the command connects again and continues where it was, up to 5 times for each part of the image. After this, the download fails. Nothing is left of it, and the next one starts at the beginning.
- What is special about a registry, such as a mirror or a certificate, is in the file [`registries`](../Images.md#certificates-mirrors-and-http).
- If Ocre [only runs signed images](../SignedImages.md#only-run-signed-images), the image must have a valid signature.

#### Differences between the systems

This is also for `ocre load` with a URL, and for `ocre run` and `ocre create` if they download the image.

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|-------|-------|--------|
| https | Always | If it is [enabled in the build](../../building/application/NuttxConfiguration.md#downloads-with-https) | If it is [enabled in the build](../../building/application/ZephyrConfiguration.md#downloads-with-https) |
| Trusted certificates | The ones of the system | The ones that were chosen in the build | The same as on NuttX |
| Expired certificates | Refused | Refused with an [option of the build](../../building/application/NuttxConfiguration.md#expired-certificates). In our samples it is off, so they are accepted, because the boards do not know the date | The same, with [this option](../../building/application/ZephyrConfiguration.md#expired-certificates) |
| Layers with gzip | Always | If it is [enabled in the build](../../building/application/NuttxConfiguration.md#images), which is the default | The same, with [this option](../../building/application/ZephyrConfiguration.md#images) |
| `ocre load`, and a server with https does not tell the length of the file | Refused only with HTTP/1 | Refused, except if the server ends the encryption before it closes the connection | Refused |
| Length of the URL of a redirection | No limit | 2500 characters in our firmware. For your own, [choose it](../../how-it-works/Platform.md#nuttx) | 2048 characters |
| [Proxy](#a-proxy-for-the-downloads) | From the usual environment variables, such as `https_proxy` | The same | The same |
| Time to connect to the server | 60 seconds | 60 seconds with http. With https, the network of NuttX decides | 3 seconds by default, with an [option of the build](../../building/application/ZephyrConfiguration.md#servers) |
| The server is too slow | Less than one byte per second, for 60 seconds | The same | The same with http. With https, the data arrives in blocks of up to 16 KB, and each one has to be complete after 60 seconds. So some servers need up to 300 bytes per second |
| Two downloads at the same time | Possible | The second one fails | The second one fails |
| Space for the image | Compared before the download, and reserved if the file system can do it | Compared before the download | The same |
| Progress | Shown, if the standard error is a terminal | Not shown | Not shown |
| Ctrl-C | Cancels the download | You get the shell back, and `ocred` finishes the download | Does nothing |
| http, to https, and back to http | Followed | Refused | Refused |

#### If a download fails

The command prints `Failed to pull 'NAME'` or `Failed to load image`, and after it the reason. `ocre run` and `ocre create` print `Failed to pull 'NAME'` too.<!-- only: website --> The same reason has the same text on all the systems, but some reasons only exist on some of them.<!-- end -->

If the reason is the image and not the network, check [this list](../Images.md#if-an-image-is-refused).

| Reason | What to do |
|--------|------------|
| `'ghcr.io/user/hello:2.0' does not exist, or it is private` | Check the name and the tag. Registries do not tell the difference to somebody who is not allowed to see it. If it is private, use [`ocre login`](#ocre-login) |
| `'ghcr.io' does not accept this user and password` | Use `ocre login` again. A token can have expired, or have no permission to read this image |
| `The registry wants the login without encryption, which is not allowed` | The registry sends the user and the password to a server with http. If you trust the network, use `--plain-http`, or `plain-http` in the file [`registries`](../Images.md#certificates-mirrors-and-http) |
| `Line 2 of '...' is not valid: '...'` | Correct the file [`registries`](../Images.md#certificates-mirrors-and-http) |
| `The registry allows no more downloads now. Try again in 60 seconds` | Docker Hub has a limit for each address. Ocre does not try it again by itself |
| `The registry has another size for a part of the image than its manifest` | The image in the registry is damaged. Push it again, or tell the author |
| `The registry has no image for this name anymore` | The tag was removed while Ocre downloaded it. Try it again |
| `The data does not match its digest` | An error in the network, or somebody has changed the data. Try it again |
| `The URL is not valid`, or `Only http and https are supported` | Write the complete URL, such as `http://example.com/hello.tar` |
| `Only http is supported. This firmware has no https` | On [NuttX](../../building/application/NuttxConfiguration.md#downloads-with-https) and [Zephyr](../../building/application/ZephyrConfiguration.md#downloads-with-https), enable https in the build <!-- only: nuttx, zephyr --> |
| `Failed to find the address of '...'` | Check the name of the server, and if the system has a DNS server |
| `Failed to connect to '...'` | Check the network, and if the server runs. The reason of the system follows |
| `The server is too slow, or does not answer` | Try it again |
| `All the connections of this firmware are in use` | Try it again, or end a container that uses the network. For more connections, change [these options](../../building/application/ZephyrConfiguration.md) in the build <!-- only: zephyr --> |
| `The answer of the server is not complete, or not valid` | The same. If a registry only has http, use `--plain-http` |
| `The server answered with the status ...` | For example, 404 for `ocre load` means that there is no such file |
| `The server does not tell the length, so the file could be incomplete` | Only `ocre load`. Use another server, or http if you trust the network |
| `Too many redirections` | For `ocre load`, use the URL where the file really is |
| `The URL of the redirection is too long`, or `The URL, or a line of the answer, is too long` | The same. This is only on NuttX and Zephyr, which have [limits](#differences-between-the-systems) <!-- only: nuttx, zephyr --> |
| `The server redirects from https to http, which is not allowed` | For `ocre load`, use the http URL directly, if you trust the network |
| `The TLS handshake with '...' failed` | The server needs another version of TLS or other algorithms.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, there can also be too little memory<!-- end --> |
| `The certificate of '...' is not trusted` | [Trust the authority](#trust-other-certificates-on-linux) that has signed the certificate.<!-- only: nuttx, zephyr --> On [NuttX](../../building/application/NuttxConfiguration.md#trusted-certificates) and [Zephyr](../../building/application/ZephyrConfiguration.md#trusted-certificates), this is done in the build<!-- end --> |
| `The certificate of '...' has expired, or is not valid yet` | If the certificate is right, check the date of the system |
| `The certificate of the server is not for '...'` | The URL must have one of the names in the certificate. An IP address only works if it is there |
| `This firmware has no trusted certificates for https` | Choose them in the build <!-- only: nuttx, zephyr --> |
| `The certificate of '...' is not accepted: 0x...` | There is another problem with the certificate. The number is the one of Mbed TLS <!-- only: nuttx, zephyr --> |
| `The proxy in '...' is not valid` | Check the value of this [variable](#a-proxy-for-the-downloads) <!-- only: nuttx, zephyr --> |
| `The proxy needs another user or password` | They are in the [variable](#a-proxy-for-the-downloads) too |
| `The proxy does not connect to '...'` | Check if the proxy allows this server and its port |
| `There is not enough space. The image needs ... KB, and ... KB are free` | [Remove an image](#ocre-image-rm) that you do not need anymore |
| `The image cannot be stored: ...` | There is no space, or the user cannot write there. The reason of the system follows |
| `Not enough memory` | Stop a container, and try it again |
| `Another download is still running` | On NuttX and Zephyr, there can only be one. Wait until it has ended <!-- only: nuttx, zephyr --> |
| `Failed to use the trusted certificates`, or `Failed to configure TLS` | On Zephyr, there are not enough resources. Stop a container, and try it again <!-- only: zephyr --> |
| `Failed to create a socket` | The same <!-- only: zephyr --> |
| `Failed to prepare https` | The same on NuttX. In QEMU, check if it has the [device for random numbers](../../building/boards/nuttx/qemu.md#start). The number is the one of Mbed TLS <!-- only: nuttx --> |

On Linux, there can also be other texts, which come from `libcurl`.

#### A proxy for the downloads

If the device can only reach the servers through a proxy, these environment variables have it, on all the systems:

| Variable | What it is |
|----------|------------|
| `http_proxy` | The proxy for http, such as `http://proxy.example.com:3128`. It can have a user and a password: `http://user:password@proxy.example.com:3128`. Write `%40` for a `@` in the password |
| `https_proxy` | The same for https. The proxy only connects us to the server, and cannot see or change the image |
| `no_proxy` | The servers that are used without the proxy, separated by commas, such as `example.com,192.0.2.1`. This is also for the names that end with `.example.com`. `*` is for all |

Each URL of a redirection can need another proxy, or none.

The variables have to be the ones of the program that downloads the image:

- Daemonless on Linux: the ones of the `ocre` command. <!-- only: daemonless -->
- With the daemon: the ones of `ocred`, for example [in its service](../Packages.md#security-of-the-daemon). <!-- only: daemon -->
- NuttX: the ones of `ocred`. Set them in the shell before you start it: <!-- only: nuttx -->

  <!-- only: nuttx -->

  ```text
  nsh> pkill -15 ocred
  nsh> set http_proxy http://proxy.example.com:3128
  nsh> set https_proxy http://proxy.example.com:3128
  nsh> ocred &
  ```

  <!-- end -->

- Zephyr: there is only one environment, for the complete firmware. If the application has `CONFIG_POSIX_ENV_SHELL`, as our firmware, the shell can change it: <!-- only: zephyr -->

  <!-- only: zephyr -->

  ```text
  ocre:~$ posix env set http_proxy=http://proxy.example.com:3128
  ocre:~$ posix env set https_proxy=http://proxy.example.com:3128
  ```

  <!-- end -->

<!-- only: nuttx, zephyr -->

On NuttX and Zephyr, the variables are lost when the device restarts. Your application can set them with `setenv()`, on NuttX before it starts `ocred`. There are also some limits: the proxy always needs a port, it cannot be a SOCKS proxy, the connection to it cannot have https, and `no_proxy` cannot have a range of addresses such as `192.0.2.0/24`.

<!-- end -->

#### Trust other certificates on Linux

The `SSL_CERT_FILE` environment variable is the path of a file with other certificates, for example if your company has its own certificate authority. The file is in the PEM format, as for the `curl` program.

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

```sh
SSL_CERT_FILE=/etc/ocre/ca.pem ocre pull registry.example.com/hello:1.0
```

<!-- end -->

These certificates are for all the servers. For only one registry, use the file [`registries`](../Images.md#certificates-mirrors-and-http).

With the daemon, it is the daemon that downloads the image. So set this variable and the ones of the proxy [for its service](../Packages.md#security-of-the-daemon), and not for the `ocre` command. <!-- only: daemon -->

### ocre image load

Loads one or more images from a file with the image layout of OCI, and prints a line for each one, such as `Loaded hello:1.0`.

Usage: `ocre image load [-t NAME] [--platform PLATFORM] [FILE|URL]`

Options:

- `-i FILE`: The same as `FILE`, as in Docker.
- `-t NAME`: The name for the image, instead of the one in the file. Only for a file with one image.
- `--platform PLATFORM`: Stores the program for another platform, as for [`ocre image pull`](#ocre-image-pull).

Without a file, it reads the standard input, except if this is a terminal. With `http://` or `https://`, it downloads the file. [Load an image from a file](../Images.md#load-an-image-from-a-file) says which programs make such files.

With the daemon, `ocre` opens the file, so it is on your computer, and your own permissions count. But a URL is downloaded by the daemon. <!-- only: daemon -->

On Zephyr, the standard input is not possible. <!-- only: zephyr -->

For a URL, the [limits](#differences-between-the-systems), the [reasons of a failure](#if-a-download-fails), the [proxy](#a-proxy-for-the-downloads) and the [certificates](#trust-other-certificates-on-linux) are the ones of `ocre pull`. The registries, and what is in the file `registries`, do not matter for it. If it fails, nothing is left of the image, and the next one starts at the beginning.

### ocre image save

Saves one or more images in one file, with the image layout of OCI.

Usage: `ocre image save [-o FILE] IMAGE...`

Options:

- `-o FILE`: The file. Without it, the image goes to the standard output, except if this is a terminal.

An image that is given with its digest has no name in the file. [Save an image](../Images.md#save-an-image) has the rest.

On Zephyr, `-o` is always necessary. <!-- only: zephyr -->

On Zephyr, do not save to the same file from two shells at the same time. Ocre does not notice it there, and the file is damaged. <!-- only: zephyr -->

### ocre image inspect

Shows what an image says about itself, before a container uses it.

Usage: `ocre image inspect [-f FIELD] IMAGE`

Options:

- `-f FIELD`: Only prints the values of this field, one in each line. If the image does not have it, it prints nothing.

It prints one line for each value, as `FIELD: VALUE`. A field that is a list is there once for each value:

| Field | What it is |
|-------|------------|
| `name` | All the names of the image |
| `signature` | The file of the [trusted key](../SignedImages.md#trust-a-key) that has signed the image, or `firmware` for a key in the firmware. It is missing if there is no valid signature, or no trusted key |
| `digest` | Its digest, complete |
| `platform` | The platform of the program that is here |
| `runtime` | The [runtime engine](../../containers/ImageFormat.md#the-runtime-engine) that a new container gets without `-r`. If this Ocre has none for it, the field is missing |
| `size` | What the layers need in the storage, in bytes |
| `created` | The date in the image |
| `program` | The path of the program in the image |
| `program_size` | Its size in bytes.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, each container needs [more memory](../Images.md#the-space) than this<!-- end --> |
| `entrypoint` | The words of `ENTRYPOINT` |
| `cmd` | The default arguments |
| `env` | The environment variables |
| `volume` | The directories where the program writes |
| `port` | The ports of `EXPOSE`, such as `80/tcp` |
| `need` | What it [needs](../Images.md#what-an-image-needs), as `NAME=TEXT`. The text is the one of the [label](../../containers/ImageFormat.md#the-labels-of-a-need) |
| `label` | All the other labels, as `NAME=VALUE` |
| `warning` | What `ocre create` would say, and what is wrong with the trusted keys |

A line feed in a value is written as `\n`, `\` as `\\`, and every other control character with its number, such as `\x1b`. A script can use this output: a new version can add fields, but the existing ones stay. The texts of `warning` can change.

### ocre image tag

Gives another name to an image that is here, for example [a short one](../Images.md#give-a-long-name-a-short-one).

Usage: `ocre image tag IMAGE NAME`

If another image has this name, it loses it.

### ocre image rm

Removes names of images from the local storage. The last name also removes the image.

Usage: `ocre image rm IMAGE...`

If a container uses the image, its last name cannot be removed, even if the container is not running, because it could not be started again. Remove the container first.

With a digest, this removes the image with all its names.

### ocre image prune

Removes the images that have no name anymore, and that no container uses. It prints each one, and then how many they are and their size.

Usage: `ocre image prune [-a] [-n]`

Options:

- `-a`: Also removes the images that have a name, if no container uses them.
- `-n`: Removes nothing, and only prints what it would remove.

It does not ask before.

## Registries

### ocre login

Saves the user and the password for a registry, for [private images](../Images.md#a-private-registry). It first asks the registry if they are right.

Usage: `ocre login -u USER [--password-stdin] REGISTRY`

Options:

- `-u USER`: The name of the user. Needed.
- `--password-stdin`: Reads the password from the standard input. Without it, the command asks for it in the terminal, and does not show what you type.

If there is already one for this registry, it is replaced. There is no option for the password itself, because other users could see it. The password is not encrypted in the file, so use a token that can only read.

With the daemon, everybody who can control it uses the same password. A client that connects over the network without encryption cannot send one. <!-- only: daemon -->

On Zephyr, `--password-stdin` is not possible. <!-- only: zephyr -->

### ocre logout

Removes the user and the password for a registry.

Usage: `ocre logout REGISTRY`

## Volumes

A volume is a directory managed by Ocre, to keep files that must outlive a container or that more than one container uses. It is created by the first container that mounts it, and it is only removed with `volume rm`. As in Docker, it also stays if the container cannot be created after all:

```sh
ocre run -v my-data:/data my-image
```

Every container that uses the same name has the same files, also at the same time, and the paths in the containers can be different:

```sh
ocre run -d -v my-data:/out writer
ocre run -d -v my-data:/in:ro reader
```

A new or empty volume shows the files that the image has at this path:

- Without `:ro`, they are copied into the volume when the container is created. As soon as something is in the volume, no other image adds or replaces files.
- With `:ro`, nothing is copied, which saves space. The container reads the files directly from its image, so a new container with a newer image has the new files. **A container that is running does not notice when another one puts something into the volume.** On Linux, it has the files of the volume after its next start.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, it has them when it is created again, or after the device has started again.<!-- end --> If the image has no files at this path, as in the example above, this does not matter: the container always sees the volume.

For this, the image does not need a [`VOLUME`](../../containers/ImageFormat.md#volumes), which only says where its program writes.

Ocre does not coordinate the containers: if two of them write to the same file, they have to agree on this themselves.

### ocre volume ls

Lists the volumes.

Usage: `ocre volume ls [--porcelain]`

In a script, use [`--porcelain`](#output-for-programs).

### ocre volume rm

Removes a volume and all the files in it.

Usage: `ocre volume rm VOLUME`

This is refused if a container uses the volume, even if the container is not running. Remove the container first.

<!-- only: daemonless -->

## Commands of the service

<!-- end -->

Only daemonless. <!-- only: website -->

<!-- only: daemonless -->

They are for the system, and not for the user. The service `ocre@USER.service` uses them, to start the containers of one user when the system starts, before anybody logs in. The administrator enables it for each user that needs it:

```sh
sudo systemctl enable --now ocre@alice.service
```

### ocre boot

Starts the containers that should be running, according to their [`--restart` policy](#start-at-boot). It prints which ones it starts, and does nothing with the ones that are already running. If one of them fails, it starts the others anyway, and the command fails.

Usage: `ocre boot`

### ocre shutdown

Stops all the containers, as [`container stop`](#ocre-container-stop) does, and returns when all of them have ended. But the next `ocre boot` starts the ones with the policies `always` and `unless-stopped` again.

Usage: `ocre shutdown`

It fails if there can still be a container that runs, for example because the list of containers cannot be read, or because the container was started outside of the PID namespace of this command.

<!-- end -->

## Output for programs

What `ps`, `image ls` and `volume ls` print is for people, and it can change in any version. With `--porcelain`, the output is for a script or another program, and it stays the same. The option comes directly after the command:

```sh
ocre ps --porcelain | while IFS="$(printf '\t')" read -r id status image detached rest; do
    echo "$id is $status"
done
```

There is one line for each entry, and no header. Without any entry, there is no output. The fields have one tab between them.

A field can be empty, such as the name of an image without a name. The shell counts several tabs as one, so `read` would put the next fields in the wrong variables. Use another program for these:

```sh
ocre image ls --porcelain | awk -F '\t' '{ print $3, $1 }'
```

| Command | Fields |
|---------|--------|
| `ocre ps --porcelain [CONTAINER]` | ID, status, image, and 1 if it is detached or 0 if not |
| `ocre image ls --porcelain [IMAGE]` | Name, size in bytes, digest, platform, and when it was created, such as `2026-12-28T12:00:00Z`. The name is empty for an image without a name |
| `ocre volume ls --porcelain` | Name |

The [status](#ocre-container-ps) is `CREATED`, `RUNNING`, `PAUSED`, `EXITED`, `STOPPED` or `ERROR`.

A new version can add fields at the end of a line, and other words for the status. So ignore the fields that you do not know. The order of the lines has no meaning. If the command fails, its [exit status](#exit-status) is not 0, and the message is in the standard error.

## Exit status

What a command returns to the shell, for example in `$?`<!-- only: zephyr -->, or in `retval` in the shell of Zephyr<!-- end -->. The numbers are the ones of other container engines.<!-- only: website --> They are the same everywhere, except [if `ocre` cannot work](#if-ocre-cannot-work).<!-- end -->

| Value | Meaning |
|-------|---------|
| 0 | The command succeeded. |
| 1 | The command failed. If it cannot write its own output, such as the list of `ocre ps`, for example because the disk is full, this is also an error. `create` and `run -d` have then still created the container. For the output of a container, this is not checked. |
| 125 | Only `run` and `start`: the container did not start. For example an option is wrong, there is no such image or container, or the container cannot be created. |
| 130 | The user ended the command with Ctrl-C. Not for [`attach`](#ocre-container-attach): it is 0 in a terminal, and 1 if the input is not a terminal. |

`run` and `start` wait for a container that is not detached (without `-d`). Then they return how the container ended, with the same numbers as [`container wait`](#ocre-container-wait) prints:

| Value | Meaning |
|-------|---------|
| 0 to 255 | The exit code of the container. |
| 127 | The container could not be executed. |
| 134 | The container was aborted by an error. |
| 137 | The container was killed. |
| 143 | The container was stopped, and it has no handler for `SIGTERM`. |
| Another one above 128 |<!-- only: website --> Only on Linux.<!-- end --> The system ended the process of the container with a signal: 128 + the number of the signal. |

A container can return any number, also 1, 125 or 130. If a script must be sure, it can create the container with `-d` and use `container wait`.

For a detached container, `run` and `start` return 0 when the container has started. `container wait` returns 0 when it could print how the container ended.

```sh
ocre run --rm my-image && echo "the program succeeded"
```

### If a command fails

It writes one line with what it could not do and the reason to the standard error.<!-- only: website --> The text is the same everywhere:<!-- end -->

```
Failed to start container: Container 'web' is already running
```

There is one exception: if an image needs more than what was given, there is a [list](../Images.md#what-an-image-needs) with one line for each need.

If something is not right, but the command can continue, it writes a line that begins with `Warning:`, also to the standard error.

A script must not look at this text, because it can change in any version. The exit status tells if the command failed. If the arguments of a command are wrong, there can be more lines, with its usage.

Without a daemon, a problem of the system, such as a full disk, can also be in the line before it, with more details for a developer. <!-- only: daemonless -->

### If `ocre` cannot work

If `ocre` cannot connect to `ocred`, `run` and `start` return 125, and the other commands 1. It is the same if `ocred` crashes or is killed while `run` or `start` waits for the container. Then the container had already started. <!-- only: daemon, nuttx -->

On NuttX and Zephyr, it is also the same if there are [too many commands](../modes/monolithic.md#differences-to-the-daemon) at the same time. <!-- only: nuttx, zephyr -->

## Shortcuts

The following shortcut commands are available for convenience:

### Container shortcuts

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

### Image shortcuts

- `images` → `image ls` - List images
- `pull` → `image pull` - Download an image from a registry
- `load` → `image load` - Load an image from a file or a URL
- `save` → `image save` - Save an image to a file

## ID validation

The IDs of containers and the names of volumes must follow specific naming conventions:

- Valid characters are lowercase alphanumeric [a-z0-9] plus underscore (\_), hyphen (-), and dot (.)
- Cannot start with a dot (.) or with a hyphen (-), which would look like an option

The names of images have [other rules](../Images.md#names).

## Environment

Daemon: <!-- only: website -->

<!-- only: daemon -->

| Variable | What it is |
|----------|------------|
| `OCRE_SOCKET` | Where the daemon listens, if there is no `-H` |
| `OCRE_KEY_FILE` | The file with your key for a `tcp://` address, if there is no `-K` |
| `OCRE_ALLOW_TCP_WITHOUT_KEY` | With `1`, it is the same as `--allow-tcp-without-key` |

The daemon downloads the images. So the variables for the proxy and for the certificates are the ones of [`ocred`](ocred.md#environment), and not the ones of this command.

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

| Variable | What it is |
|----------|------------|
| `OCRE_WORKDIR` | The working directory, if there is no `-w`. `sudo` normally removes it |
| `XDG_DATA_HOME` | If it is set, the default working directory is `$XDG_DATA_HOME/ocre` |
| `http_proxy`, `https_proxy`, `no_proxy` | The [proxy](#a-proxy-for-the-downloads) for all the downloads of images |
| `SSL_CERT_FILE` | A file with the certificates that are trusted for https, instead of the ones of the system |

<!-- end -->

## Files

Daemon: <!-- only: website -->

<!-- only: daemon -->

| Path | What it is |
|------|------------|
| `/run/ocre/ocre.sock` | The default control socket |
| `/etc/ocre/registries` | [Mirrors, certificates and http](../Images.md#certificates-mirrors-and-http) of registries. It does not have to exist |
| `/etc/ocre/trust` | The [trusted keys](../SignedImages.md#trust-a-key) for signed images. It does not have to exist |

In a [build from the source](../modes/daemon.md#build-it-from-the-source), the default control socket is `/tmp/ocre.sock`, and `./src/ocre/etc/ocre` takes the place of `/etc/ocre`.

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

| Path | What it is |
|------|------------|
| `~/.local/share/ocre` | The default working directory. It is created if it does not exist. Only this user can read it |
| `/etc/ocre/registries` | [Mirrors, certificates and http](../Images.md#certificates-mirrors-and-http) of registries. It does not have to exist |
| `/etc/ocre/trust` | The [trusted keys](../SignedImages.md#trust-a-key) for signed images. It does not have to exist |
| `$XDG_RUNTIME_DIR/containers/auth.json`, `~/.docker/config.json` | The [passwords](../Images.md#a-private-registry) that Podman and Docker have saved |

In a [build from the source](../modes/daemonless.md#working-directory), the default working directory is `./src/ocre/var/lib/ocre`, and `./src/ocre/etc/ocre` takes the place of `/etc/ocre`.

<!-- end -->

On NuttX and Zephyr, the [state information](../../how-it-works/StateInformation.md) is in the flash. The configuration says where. <!-- only: nuttx, zephyr -->

## Examples

```sh
# Pull an image from a registry
ocre pull ghcr.io/project-ocre/samples/hello-world:0.9

# Load an image from a file
ocre load hello.tar

# List images
ocre images

# Create and run a container
ocre run -d -n mycontainer -e ENV_VAR=value hello:1.0

# List containers
ocre ps

# Wait for container to finish
ocre wait mycontainer

# Remove container
ocre rm mycontainer
```

## See also

- [`ocred`](ocred.md), the daemon <!-- only: daemon -->
- [`ocre-image`](ocre-image.md), the program that builds images
- [Images](../Images.md), with their names, their needs, and the messages if one is refused
- [Using virtual files](../vfs/README.md), with the option `-D`
- [Install on Linux](../Packages.md), for the services, the users and the security
- [Remote control](../RemoteControl.md), for the daemon of another computer <!-- only: daemon -->
- [Daemon](../modes/daemon.md), for how it works <!-- only: daemon -->
- [Daemonless](../modes/daemonless.md), for how it works <!-- only: daemonless -->
- [Monolithic](../modes/monolithic.md), for how it works on NuttX and Zephyr, and the differences <!-- only: nuttx, zephyr -->
