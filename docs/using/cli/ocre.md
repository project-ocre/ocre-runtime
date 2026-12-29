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
ocre [-w WORKDIR] [-v] COMMAND [ARG...]
```

<!-- end -->

NuttX and Zephyr: <!-- only: website -->

<!-- only: nuttx, zephyr -->

```
ocre [-v] COMMAND [ARG...]
```

<!-- end -->

## Description

`ocre` runs WebAssembly containers. The commands look like the ones of Docker, but there are fewer options, and everything behind them is simpler. The images are not the same: Ocre cannot run the ones made for Docker.

Most commands have a short form, and the documentation normally uses it: `ocre run` is the same as `ocre container run`. [Shortcuts](#shortcuts) has the list.

### Users and permissions

Daemon: <!-- only: website -->

<!-- only: daemon -->

- Only root and the members of the group `ocre` can use the daemon that is a service of the system. To join the group, run `sudo usermod -aG ocre "$USER"`, and log in again.
- The containers run as the user `ocre`, and not as the one who types the command. So the directories and files of `-v` are the ones that this user can read. [Mount a directory](../Packages.md#mount-a-directory) has the solutions.
- Do not use `sudo` for the commands.

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

- The containers run as the user who starts them. So the directories and files of `-v` are the ones that this user can read.
- Each user has a different working directory, also root. So `sudo ocre` shows the containers of root, and not the ones of who types it. Do not use `sudo` for your own containers.

<!-- end -->

On NuttX and Zephyr, there are no users. Everybody who can use a shell of the device can control all the containers. <!-- only: nuttx, zephyr -->

## Options

These come before the command.<!-- only: daemon --> `-v` must be the last one.<!-- end --><!-- only: daemonless --> `-w` must be the first one.<!-- end -->

- `ocre -H ADDRESS`:<!-- only: website --> Only the daemon.<!-- end --> Where the daemon listens: `unix://PATH`, only the path, or `tcp://HOST:PORT`. The default is `/run/ocre/ocre.sock`. [Remote control](../RemoteControl.md) explains the last one. <!-- only: daemon -->
- `ocre -K KEY_FILE`:<!-- only: website --> Only the daemon.<!-- end --> The file with your [key](../RemoteControl.md#with-a-key) for a `tcp://` address. <!-- only: daemon -->
- `ocre --allow-tcp-without-key`:<!-- only: website --> Only the daemon.<!-- end --> Everybody in the network between you and the daemon can read and change what you send and get. Without this option, `ocre` only uses `tcp://` for `127.0.0.1` and `[::1]`. <!-- only: daemon -->
- `ocre -w WORKDIR`:<!-- only: website --> Only daemonless.<!-- end --> The working directory, with the images, the containers and the volumes. Without it, the environment variable `OCRE_WORKDIR` is used, and then the [default](#files). <!-- only: daemonless -->
- `ocre -v`: Writes more to the standard error.<!-- only: daemon --> With the daemon, these are the requests to it, and its responses. The messages of the runtime engine are in the log of the daemon.<!-- end --><!-- only: daemonless --> Without a daemon, these are the messages of Ocre and of the runtime engine, until the container starts.<!-- end --><!-- only: nuttx, zephyr --> On NuttX and Zephyr, it shows nothing more: the messages are where `ocred` was started, or in the log of Zephyr.<!-- end -->

## General commands

### `help`

Shows all the commands.

Usage: `ocre help`

There is also `ocre container help`, `ocre image help` and `ocre volume help`, for the commands of a group. If the arguments of a command are missing, it shows its own help, for example `ocre run`.

### `version`

Shows the version of Ocre, and how it was built.

Usage: `ocre version`

It prints:

- Ocre version
- Mode: <!-- only: daemon -->`daemon`<!-- end --><!-- only: website -->, <!-- end --><!-- only: daemonless -->`daemonless`<!-- end --><!-- only: website --> or <!-- end --><!-- only: nuttx, zephyr -->`monolithic`<!-- end -->
- Commit ID
- Build information
- Build date

## Containers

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
| `-v` | If the source is an absolute path, it is a directory or a file of the host. Anything else is the name of a [volume](#volumes), which is created if it does not exist. The mount point is an absolute path in the container, and cannot be `/`. With `:ro`, the container can only read what is mounted. [Files](../../containers/WritingContainers.md#files) has all the rules |
| `-D` | [Using virtual files](../vfs/README.md) describes the drivers, and [Mounting](../vfs/Mounting.md) how to write this option. Some drivers are [experimental](../vfs/README.md#stable-and-experimental) |
| `-k` | `filesystem`, `networking` or `ocre:shared_heap`. [Capabilities](../../containers/WritingContainers.md#capabilities) explains them. The container is not created with `ocre:api`, which older versions had: [use virtual files](../../containers/FromOcreApi.md) instead.<!-- only: nuttx, zephyr --> It is also not created with `ocre:shared_heap`, if the build does not have it.<!-- end --> Any other one that does not exist is ignored without an error |
| `-r` | The default is `wamr/wasip1`, which runs WebAssembly. There are only others if the program has a [custom runtime engine](../../building/application/CustomRuntime.md) |
| `--rm` | The container is also removed if it fails to start. `container wait` only tells how it ended if it was already waiting when the container exited |

On Linux, the user that runs the container must be allowed to read the source of `-v`, and to enter it. Otherwise the container is not created, and the command tells which user cannot read which directory. This is checked again each time that the container starts. <!-- only: daemon -->With the daemon of the package, this user is [`ocre`](../Packages.md#mount-a-directory).<!-- end -->

If the container cannot be created, the command prints `Failed to create container`, and [the reason](#if-a-command-fails).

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

On NuttX and Zephyr, they are `CREATED`, as if they had never been started. The logs and the exit codes are lost, because they are only in RAM. <!-- only: nuttx, zephyr -->

With the daemon, this happens each time that `ocred` starts. A container that is still running, because only the daemon has crashed, is not touched. <!-- only: daemon -->

On NuttX, it also happens each time that `ocred` starts, and not only after a restart of the device. <!-- only: nuttx -->

Without a daemon, a service of the system has to run [`ocre boot`](#boot). <!-- only: daemonless -->

### `container run`

Creates and starts a container in the Ocre context.

Usage: `ocre container run [options] IMAGE [ARG...]`

The options are the same as for [`container create`](#container-create), which also explains the policies of `--restart`.

With `-d`, this prints the ID of the container, and succeeds as soon as the container is started. Without `-d`, it waits until the container has ended, and its [exit status](#exit-status) is the one of the container.

Ctrl-C kills a container without `-d`. It reads what you type, and Ctrl-D at the start of a line ends its input. If you type a line before it has ended, this line can still go to it, and not to the shell.<!-- only: zephyr --> On Zephyr, there are [some differences](../modes/monolithic.md#input-and-output).<!-- end -->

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

The container gets an emulated `SIGTERM`. A program can have a [handler](../../containers/WritingContainers.md#stop) for it, to save its data and close its connections. Then it ends by itself, and `container wait` prints its exit code. Without a handler, it ends immediately, and `container wait` prints 143.

This returns when the container has ended. As with `container kill`, it does not start again because of its `--restart` policy.

### `container kill`

Kills a container in the Ocre context. It ends immediately, without a chance to save anything. Use [`container stop`](#container-stop) if it should have one.

Usage: `ocre container kill CONTAINER`

The container must be in RUNNING or PAUSED status to be killed, or be about to start again because of its `--restart` policy. It does not start again after this.

This returns when the container has ended, so `ocre container rm` and `ocre container start` work right after it. If this takes too long, press Ctrl-C. This only ends the command, and the container still ends as soon as possible.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, this can happen with [AOT images](../../containers/WritingContainers.md#aot-images). With MCUmgr on Zephyr there is no keyboard, so the command gives up by itself after 10 seconds. `container stop` does the same after it has killed the container.<!-- end -->

### `container pause`

Suspends a container that is running, until `container unpause`.

Usage: `ocre container pause CONTAINER`

It keeps its memory and its open files, but does not use the processor. Nobody answers its network connections, so the other side can give up. The clocks continue. It is still possible to kill it.

The program does not notice this. For example, a `read()` that waits does not fail, and also gets what arrived in the meantime. A `sleep()` that is over ends as soon as the container continues. `container stop` also works while it is paused: then the container continues, and gets `SIGTERM`.

On NuttX and Zephyr, there is a limit for [AOT images](../../containers/WritingContainers.md#aot-images). <!-- only: nuttx, zephyr -->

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
| 128 + N | Its process ended because of signal N, which is an error in the runtime engine. For example, 139 is an invalid memory access (128 + 11).<!-- only: website --> Only on Linux.<!-- end --> |

Press Ctrl-C to stop waiting. The container keeps running.

### `container logs`

Shows the output of a container.

Usage: `ocre container logs [-f] CONTAINER`

Options:

- `-f`: Also shows the new output, until the container stops. It continues if the container starts again because of its `--restart` policy.

These are the last lines that the container wrote since the user last started it, up to a maximum size. The standard output and the standard error are separate, so for example `ocre logs web 2> /dev/null` does not show the errors.

On Linux, the logs are in the [directory of the container](../../how-it-works/StateInformation.md#containers), with up to 1 MB for each one. This can be changed when [Ocre is built](../../contributing/BuildSystemLinux.md#build-time-variables).

On NuttX and Zephyr, they are in RAM, with 4 KB for each container by default. They are lost when `ocred` ends or the device restarts. The size is an option of the configuration, for [NuttX](../../building/application/NuttxConfiguration.md#logs-of-the-containers) and for [Zephyr](../../building/application/ZephyrConfiguration.md#logs-of-the-containers). <!-- only: nuttx, zephyr -->

On Linux, the logs of a detached container also have the errors of the runtime engine, for example why it was aborted. For the other containers, these go to<!-- only: daemon --> the log of the daemon<!-- end --><!-- only: website --> or, without a daemon, to<!-- end --><!-- only: daemonless --> the standard error of `ocre`<!-- end -->. If the output of the container was redirected by an application that uses the API, there are no logs.

Press Ctrl-C to stop `-f`. This only ends the command, and the container keeps running.<!-- only: zephyr --> With MCUmgr on Zephyr there is no keyboard, so `-f` is not possible.<!-- end -->

### `container attach`

Connects your terminal to a container that is running or paused.

Usage: `ocre container attach [--detach-keys KEYS] CONTAINER`

It shows the new output of the container, and sends what you type to it. To see what the container wrote before, use [`container logs`](#container-logs). It ends when the container stops. If the container is paused, there is no new output until `container unpause`, but the keys below still work.

| Keys | What they do |
|------|--------------|
| **Ctrl-X, then D** | Leave, and the container keeps running. D is without Ctrl. [Other keys](#other-keys-to-leave) can be chosen |
| **Ctrl-C** | Kill the container. It does not start again, even with a `--restart` policy |
| **Ctrl-D** | At the start of a line, end the input of the container. What happens then depends on its program. Many of them end, such as `cat` |

More than one can be attached at the same time, on Linux at most 16 for each container. All of them see the same output, and can type. The container does not wait for them, so if one of them is very slow, it misses a part of the output.

The container only gets the input if it was created with `-d` and `-i`:

```sh
ocre run -d -i -n my_cat cat.wasm
ocre attach my_cat
```

The standard output and the standard error are separate, so for example `ocre attach web 2> errors.txt` works. If the input is not a terminal, it is sent without looking for any special keys.

<!-- only: nuttx, zephyr -->

There are some differences on NuttX and Zephyr:

- Who types a line sees it immediately, and the others only see what the container answers.
- A line can have at most 127 characters.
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

### `container ps`

Lists containers in the Ocre context.

Usage: `ocre container ps [--porcelain] [CONTAINER]`

When called without arguments, lists all containers. When called with a container ID, shows information for that specific container.

The status is one of these:

| Status | What it means |
|--------|---------------|
| `CREATED` | It was never started.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, also if it does not run after a restart<!-- end --> |
| `RUNNING` | It is running |
| `PAUSED` | It is suspended by [`container pause`](#container-pause) |
| `EXITED` | It has ended by itself, also because of an error |
| `STOPPED` | It has ended because of [`container stop`](#container-stop), [`container kill`](#container-kill) or Ctrl-C, or on Linux because <!-- only: daemon -->the daemon or <!-- end -->the system was stopped |
| `ERROR` | It cannot be used anymore, for example because the new version of Ocre does not have an option that it needs. It can only be removed |

`EXITED` and `STOPPED` stay until the next start. [`container wait`](#container-wait) prints the exit code.

In a script, use [`--porcelain`](#output-for-programs).

### `container rm`

Removes a non-running, non-paused container from the Ocre context.

Usage: `ocre container rm CONTAINER`

The container must be in EXITED, STOPPED, CREATED or ERROR status to be removed.

## Images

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
- An image is refused if the server uses https and does not tell the length of the image, which is rare. Otherwise somebody in the network could cut the image.
- The download can take as long as it needs. It fails if the server sends nothing, or less than one byte per second, for 60 seconds.

#### Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|-------|-------|--------|
| https | Always | If it is [enabled in the build](../../building/application/NuttxConfiguration.md#downloads-with-https) | If it is [enabled in the build](../../building/application/ZephyrConfiguration.md#downloads-with-https) |
| Trusted certificates | The ones of the system | The ones that were chosen in the build | The same as on NuttX |
| Expired certificates | Refused | Refused with an [option of the build](../../building/application/NuttxConfiguration.md#expired-certificates). In our samples it is off, so they are accepted, because the boards do not know the date | The same, with [this option](../../building/application/ZephyrConfiguration.md#expired-certificates) |
| A server with https that does not tell the length of the image | Refused only with HTTP/1 | Refused, except if the server ends the encryption before it closes the connection | Refused |
| Length of the URL of a redirection | No limit | 2500 characters in our firmware. For your own, [choose it](../../how-it-works/Platform.md#nuttx) | 2048 characters |
| [Proxy](#a-proxy-for-the-downloads) | From the usual environment variables, such as `https_proxy` | The same | The same |
| Time to connect to the server | 60 seconds | 60 seconds with http. With https, the network of NuttX decides | 3 seconds by default, with an [option of the build](../../building/application/ZephyrConfiguration.md#servers) |
| Two downloads at the same time | Possible, but not of the same image | The second one fails | The second one fails |
| Progress | Shown, if the output is a terminal | Not shown | Not shown |
| Ctrl-C | Cancels the download | You get the shell back, and `ocred` finishes the download | Does nothing |
| http, to https, and back to http | Followed | Refused | Refused |

#### If a download fails

The command prints `Failed to download 'URL'`, and after it the reason.<!-- only: website --> The same reason has the same text on all the systems, but some reasons only exist on some of them.<!-- end -->

| Reason | What to do |
|--------|------------|
| `The URL is not valid`, or `Only http and https are supported` | Write the complete URL, such as `http://example.com/image.wasm` |
| `Only http is supported. This firmware has no https` | On [NuttX](../../building/application/NuttxConfiguration.md#downloads-with-https) and [Zephyr](../../building/application/ZephyrConfiguration.md#downloads-with-https), enable https in the build <!-- only: nuttx, zephyr --> |
| `Failed to find the address of '...'` | Check the name of the server, and if the system has a DNS server |
| `Failed to connect to '...'` | Check the network, and if the server runs. The reason of the system follows |
| `The server is too slow, or does not answer` | Try it again |
| `The answer of the server is not complete, or not valid` | The same |
| `The server answered with the status ...` | For example, 404 means that there is no such file |
| `The server does not tell the length, so the file could be incomplete` | Use another server, or http if you trust the network |
| `Too many redirections` | Use the URL where the file really is |
| `The URL of the redirection is too long`, or `The URL, or a line of the answer, is too long` | The same. This is only on NuttX and Zephyr, which have [limits](#differences-between-the-systems) <!-- only: nuttx, zephyr --> |
| `The server redirects from https to http, which is not allowed` | Use the http URL directly, if you trust the network |
| `The TLS handshake with '...' failed` | The server needs another version of TLS or other algorithms.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, there can also be too little memory<!-- end --> |
| `The certificate of '...' is not trusted` | [Trust the authority](#trust-other-certificates-on-linux) that has signed the certificate.<!-- only: nuttx, zephyr --> On [NuttX](../../building/application/NuttxConfiguration.md#trusted-certificates) and [Zephyr](../../building/application/ZephyrConfiguration.md#trusted-certificates), this is done in the build<!-- end --> |
| `The certificate of '...' has expired, or is not valid yet` | If the certificate is right, check the date of the system |
| `The certificate of the server is not for '...'` | The URL must have one of the names in the certificate. An IP address only works if it is there |
| `This firmware has no trusted certificates for https` | Choose them in the build <!-- only: nuttx, zephyr --> |
| `The certificate of '...' is not accepted: 0x...` | There is another problem with the certificate. The number is the one of Mbed TLS <!-- only: nuttx, zephyr --> |
| `The proxy in '...' is not valid` | Check the value of this [variable](#a-proxy-for-the-downloads) <!-- only: nuttx, zephyr --> |
| `The proxy needs another user or password` | They are in the [variable](#a-proxy-for-the-downloads) too <!-- only: nuttx, zephyr --> |
| `The proxy does not connect to '...'` | Check if the proxy allows this server and its port <!-- only: nuttx, zephyr --> |
| `Failed to create file`, or `Failed to write the file` | There is no space, or the user cannot write there |
| `Not enough memory` | Stop a container, and try it again |
| `Another download of this image is still running` | Wait until it has ended |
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
SSL_CERT_FILE=/etc/ocre/ca.pem ocre pull https://images.example.com/hello-world.wasm
```

<!-- end -->

With the daemon, it is the daemon that downloads the image. So set this variable and the ones of the proxy [for its service](../Packages.md#security-of-the-daemon), and not for the `ocre` command. <!-- only: daemon -->

### `image rm`

Removes an image from local storage.

Usage: `ocre image rm IMAGE`

This is refused if a container uses the image, even if the container is not running, because it could not be started again. Remove the container first.

## Volumes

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

<!-- only: daemonless -->

## Commands of the service

<!-- end -->

Only daemonless. <!-- only: website -->

<!-- only: daemonless -->

They are for the system, and not for the user. The service `ocre@USER.service` uses them, to start the containers of one user when the system starts, before anybody logs in. The administrator enables it for each user that needs it:

```sh
sudo systemctl enable --now ocre@alice.service
```

### `boot`

Starts the containers that should be running, according to their [`--restart` policy](#start-at-boot). It prints which ones it starts, and does nothing with the ones that are already running. If one of them fails, it starts the others anyway, and the command fails.

Usage: `ocre boot`

### `shutdown`

Stops all the containers, as [`container stop`](#container-stop) does, and returns when all of them have ended. But the next `ocre boot` starts the ones with the policies `always` and `unless-stopped` again.

Usage: `ocre shutdown`

<!-- end -->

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

The [status](#container-ps) is `CREATED`, `RUNNING`, `PAUSED`, `EXITED`, `STOPPED` or `ERROR`.

A new version can add fields at the end of a line, and other words for the status. So ignore the fields that you do not know. The order of the lines has no meaning. If the command fails, its [exit status](#exit-status) is not 0, and the message is in the standard error.

## Exit status

What a command returns to the shell, for example in `$?`<!-- only: zephyr -->, or in `retval` in the shell of Zephyr<!-- end -->. The numbers are the ones of other container engines.<!-- only: website --> They are the same everywhere, except [if `ocre` cannot work](#if-ocre-cannot-work).<!-- end -->

| Value | Meaning |
|-------|---------|
| 0 | The command succeeded. |
| 1 | The command failed. |
| 125 | Only `run` and `start`: the container did not start. For example an option is wrong, there is no such image or container, or the container cannot be created. |
| 130 | The user ended the command with Ctrl-C. |

`run` and `start` wait for a container that is not detached (without `-d`). Then they return how the container ended, with the same numbers as [`container wait`](#container-wait) prints:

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
ocre run --rm image.wasm && echo "the program succeeded"
```

### If a command fails

It writes one line with what it could not do and the reason to the standard error.<!-- only: website --> The text is the same everywhere:<!-- end -->

```
Failed to start container: Container 'web' is already running
```

A script must not look at this text, because it can change in any version. The exit status tells if the command failed. If the arguments of a command are wrong, there can be more lines, with its usage.

Without a daemon, a problem of the system, such as a full disk, can also be in the line before it, with more details for a developer. <!-- only: daemonless -->

### If `ocre` cannot work

If `ocre` cannot connect to `ocred`, `run` and `start` return 125, and the other commands 1. It is the same if `ocred` crashes or is killed while `run` or `start` waits for the container. Then the container had already started. <!-- only: daemon, nuttx -->

On NuttX and Zephyr, it is also the same if there are [too many commands](../modes/monolithic.md#differences-to-the-daemon) at the same time. <!-- only: nuttx, zephyr -->

Without a daemon, all the commands return 1 if `ocre` cannot use its working directory, also `run` and `start`. <!-- only: daemonless -->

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
- `pull` → `image pull` - Pull an image

## ID validation

Container and image IDs, and the names of volumes, must follow specific naming conventions:

- Valid characters are lowercase alphanumeric [a-z0-9] plus underscore (\_), hyphen (-), and dot (.)
- Cannot start with a dot (.) or with a hyphen (-), which would look like an option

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
| `http_proxy`, `https_proxy`, `no_proxy` | The proxy for `ocre pull` |
| `SSL_CERT_FILE` | A file with the certificates that `ocre pull` trusts for https, instead of the ones of the system |

<!-- end -->

## Files

Daemon: <!-- only: website -->

<!-- only: daemon -->

| Path | What it is |
|------|------------|
| `/run/ocre/ocre.sock` | The default control socket |

In a [build from the source](../modes/daemon.md#build-it-from-the-source), the default control socket is `/tmp/ocre.sock`.

<!-- end -->

Daemonless: <!-- only: website -->

<!-- only: daemonless -->

| Path | What it is |
|------|------------|
| `~/.local/share/ocre` | The default working directory. It is created if it does not exist. Only this user can read it |

In a [build from the source](../modes/daemonless.md#working-directory), the default working directory is `./src/ocre/var/lib/ocre`.

<!-- end -->

On NuttX and Zephyr, the [state information](../../how-it-works/StateInformation.md) is in the flash. The configuration says where. <!-- only: nuttx, zephyr -->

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

## See also

- [`ocred`](ocred.md), the daemon <!-- only: daemon -->
- [Using virtual files](../vfs/README.md), with the option `-D`
- [Install on Linux](../Packages.md), for the services, the users and the security
- [Daemon](../modes/daemon.md), for how it works <!-- only: daemon -->
- [Daemonless](../modes/daemonless.md), for how it works <!-- only: daemonless -->
- [Monolithic](../modes/monolithic.md), for how it works on NuttX and Zephyr, and the differences <!-- only: nuttx, zephyr -->
