<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon for Linux

In this mode, a program that is always running, `ocred`, controls the containers, and each one has its own process. The [`ocre`](../cli/ocre.md) command sends requests to it.

NuttX also has a program with the name `ocred`, but there, the containers are its threads. This is the [monolithic](monolithic.md) mode, and its page has a [table with the differences](monolithic.md#differences-to-the-daemon).

## When to use it

- On a device where several people or programs control the same containers.
- If the containers should start together with the system.
- On a device that you control [from another computer](../RemoteControl.md).

[Daemonless](daemonless.md) is the other mode with this command. [Daemon or daemonless](../Packages.md#daemon-or-daemonless) compares them.

To get it, install the packages [`ocre-server` and `ocre-client`](../Packages.md#with-the-daemon), or run [Ocre in Docker or Podman](../OciImage.md).

## How it works

There are two programs. `ocred` runs all the time and has the containers. `ocre` is the command line: it sends a request to `ocred` through a UNIX domain socket, and shows the answer.

The containers are in the working directory. They exist until they are removed with `ocre rm`, or when they exit if they were created with `--rm`. When the daemon starts again, it finds all of them there. Check [state information](../../how-it-works/StateInformation.md) for the files.

If a request fails, the answer has the reason, and `ocre` shows it.

The daemon also downloads the images, and not the client. But the client opens the files of `ocre load` and `ocre save`, so your own permissions count for them.

The memory of `ocre:shared_heap` is common to all the containers in the same working directory.

### The processes

Each container runs in its own process, with another one that supervises it.

For each request, the daemon starts a helper, which is a process that ends after the response. It does the same as the [daemonless](daemonless.md#how-it-works) program:

- To start a container, it starts its [supervisor](daemonless.md#how-it-works), which starts the process that runs it.
- If the container is running, it sends the request to the supervisor.
- If it is not running, everything about the container is in its files.
- While somebody is attached to a container, it copies the input and the output between them.

So if the process of a container crashes, or if the daemon itself does, the other containers are not affected:

| What happens | Containers that are running |
| ------------ | --------------------------- |
| The process of a container crashes | Only this one ends. `ocre ps` shows it as `EXITED`. |
| The daemon crashes | They keep running. The next daemon controls them. |
| The daemon is stopped with `SIGTERM` or Ctrl-C | They are stopped, and killed after 10 seconds. The next daemon starts the ones with the policies `always` and `unless-stopped` |
| The system shuts down | The same |
| The system loses its power | They end immediately. The next daemon starts the same ones, and the others are shown as `EXITED` |

A container with a [restart policy](daemonless.md#restart-policy) also starts again if the daemon has crashed, because its supervisor does this.

When the daemon starts, it first starts the containers that [should start at boot](../cli/ocre.md#start-at-boot), and then serves its clients.

## Start and stop it

The package has a [service](../Packages.md#start-with-the-system) for it. Without the package, start `ocred` before the first `ocre` command. It does not go to the background by itself. To stop it, send a `SIGTERM` to it, or press Ctrl-C if you did not start it with `&`. This also stops all the running containers, as [`ocre stop`](../cli/ocre.md#ocre-container-stop) does. So it can take 10 seconds, if a container does not end by itself.

The page of [`ocred`](../cli/ocred.md#options) has its options and signals.

## The control socket

The daemon does not start if the working directory, the control socket, or the PID file are in use by another daemon. To run more than one, give each one its own `-w` and `-H`. The default socket is `/run/ocre/ocre.sock` in the package, and `/tmp/ocre.sock` in a build from the source.

The client only trusts a daemon that is run by the same user or by root. Anybody can create a socket in a directory like `/tmp`, and would get the input and output of whoever connects to it by mistake. The exception is `/run/ocre/ocre.sock`, the socket of the [package](../Packages.md): there, the client also trusts the user that owns `/run/ocre`, because only root can create this directory.

If the control socket is not the default, the client needs to know about it, either from the `-H` option, which must come before the command, or from the `OCRE_SOCKET` environment variable:

```sh
./src/programs/daemon/ocre -H /run/ocre.sock ps
OCRE_SOCKET=/run/ocre.sock ./src/programs/daemon/ocre ps
```

Whoever can connect to the control socket can run containers and mount directories with the permissions of the daemon. For this reason, only the user that runs the daemon and root can connect to it, unless there is a group for it. The daemon does not check who connects: the system does it, with the permissions of the socket. The [package](../Packages.md#security-of-the-daemon) has a user and a group only for this.

To control the daemon from another computer, see [Remote control](../RemoteControl.md).

## Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the client that starts it. So it is possible to use pipes and redirections:

```sh
echo hello | ocre run cat > output.txt
ocre run cat < input.txt | ocre run count
```

If nobody reads the output of a container anymore, writing to it fails. If the `ocre` command is interrupted, for example with [Ctrl-C](#ctrl-c), the container is killed.

A detached container has no input, unless it was created with `-i`, and its output only goes to its log. Use [`ocre attach`](../cli/ocre.md#ocre-container-attach) to connect to it. There, Ctrl-X and then D leaves it running, Ctrl-C kills it, and Ctrl-D ends its input. At the end of a file or a pipe, the container still waits for more. Use [`ocre logs`](../cli/ocre.md#ocre-container-logs) to see it. The output of the other containers is also in their logs.

The supervisor of the container receives its output, and writes it to the log and to where it should go. If this is a terminal, or only the log, then the container also writes to a terminal, so each line appears immediately. Otherwise it is a pipe, and many programs only write when they have a large block, or when they exit.

If nobody reads the output, for example because the connection to the terminal is lost, the container waits, but `ocre ps`, `ocre stop` and `ocre kill` still work.

## Ctrl-C

What it does depends on the command:

| Command | Ctrl-C |
|---------|--------|
| `ocre run` and `ocre start` of a container that is not detached | Kills the container |
| `ocre attach` | Kills the container |
| `ocre attach` with an input that is not a terminal, and `ocre logs -f` | Only stop showing the output |
| `ocre wait` | Stops waiting, and the container keeps running |
| `ocre stop` | Stops waiting. The container was asked to end, but if it takes too long, nobody kills it |
| `ocre pull`, and `ocre load` | Cancels it. Nothing of the image is left, except if Ocre had already read all of it. Check it with `ocre images` |
| Any other | Ends the command |

If this kills the container, you get the shell back when it has ended. If this takes too long, press Ctrl-C again. In all the other cases, you get the shell back at once. This is the same if the command is a part of a pipeline, such as `ocre logs -f web | cat`. The exit status is 130. Only `ocre attach` is different: it is 0 in a terminal, because the command ends together with the container, and 1 if its input is not a terminal.

If the terminal is gone, for example because a connection was lost, `ocre attach` leaves the container running. The other commands do the same as with Ctrl-C.

## Limits

- Everybody who can use the control socket controls all the containers. There are no containers that belong to one user.
- At most 16 clients can be attached to one container at the same time.
- While `ocred` does not run, the commands for containers and images fail.

## Build it from the source

This is for anyone who does not use the package.

Make sure you are using the [Devcontainer](../../building/Devcontainers.md) or have the necessary
tools for Linux described in the [Building for Linux](../../building/Linux.md) guide.

The daemon is a part of the normal build. From the root of the repository, or from anywhere else, create a build directory:

```sh
mkdir build
cd build
```

Configure and build. Make sure `..` points to the root of the ocre-runtime source tree:

```sh
cmake ..
make
```

### Run it

Start the daemon:

```sh
./src/programs/daemon/ocred/ocred
```

Note that this command should be run from the build directory
(i.e. the directory that contains `./src/ocre/var/lib/ocre/`),
unless another working directory is specified with the `-w` option.

On another terminal, run the client:

```sh
./src/programs/daemon/ocre ps
```

The commands are the ones in the page of [`ocre`](../cli/ocre.md). Just replace `ocre` with `./src/programs/daemon/ocre`.

The build does not include any images. `ocre run` downloads the ones that have a [full name](../Images.md#full-names-and-local-names). You can also [load them from a file](../Images.md#load-an-image-from-a-file), or choose images to [add in the build](../../building/Linux.md#images).

## Your own programs

A program in C can control the daemon with the [client library](../../building/application/ClientLibrary.md), which has the same functions as the Ocre Library. The `ocre` command uses it too.

In another language, use the [control protocol](../../how-it-works/ControlProtocol.md) between the client and the daemon. If they do not speak the same version of it, the requests are refused, and the message names both versions.
