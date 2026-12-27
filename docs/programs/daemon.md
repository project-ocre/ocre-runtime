<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon

The `ocred` daemon manages the containers, and the `ocre` command line controls it through a UNIX domain socket. Each container runs in its own process, with another one that supervises it. It is only available on Linux. NuttX has [another program](nuttx.md) with the same name.

This page is for who builds the daemon from the source, or wants to know how it works. The short reference of the two programs, which is also their manual page, is in [`ocred`](../cli/ocred.md) and [`ocre` with the daemon](../cli/daemon.md).

The [daemonless](daemonless.md) program is another way to use Ocre, with the same commands but without a daemon. [Daemon or daemonless](../Packages.md#daemon-or-daemonless) compares them, to choose one.

To install it as a service of the system, use the [`ocre-daemon` package](../Packages.md). It is also the program of the [OCI image](../OciImage.md). This page describes a build from the source, where the paths are different.

## Building

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Get Started with Linux](../GetStartedLinux.md) guide.

The daemon is part of the main library build. From the root of the repository, or from anywhere else, create a build directory:

```sh
mkdir build
cd build
```

Configure and build. Make sure `..` points to the root of the ocre-runtime source tree:

```sh
cmake ..
make
```

## Running

Run the daemon:

```sh
./src/programs/daemon/ocred/ocred
```

Note that this command should be run from the build directory
(i.e. the directory that contains files in the relative path `./src/ocre/var/lib/ocre/images/`),
unless another working directory is specified with the `-w` option.

On another terminal, run the client:

```sh
./src/programs/daemon/ocre ps
```

The commands are the ones described in the [Ocre CLI](../cli/commands.md) documentation. Just replace `ocre` with `./src/programs/daemon/ocre`.

The build does not include any images. Download them with [`ocre pull`](../cli/commands.md), or choose images to [add in the build](../BuildSystemLinux.md#images).

To stop the daemon, press Ctrl-C or send a `SIGTERM` to it. This also stops all the running containers, as [`ocre stop`](../cli/commands.md#container-stop) does. So it can take 10 seconds, if a container does not end by itself.

## How it works

The containers are in the working directory. They exist until they are removed with `ocre rm`, or when they exit if they were created with `--rm`. When the daemon starts again, it finds all of them there. Check [state information](../StateInformation.md) for the files.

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

When the daemon starts, it first starts the containers that [should start at boot](../cli/commands.md#start-at-boot), and then serves its clients.

The images are also downloaded by the daemon, and not by the client. If the client is interrupted, the download is cancelled.

The memory of `ocre:shared_heap` is common to all the containers in the same working directory.

## Daemon options

- `-v`: Also write each request and its answer. If a request fails, this has the reason that the client gets. Without this option, the daemon only writes what happens to the containers, and the problems of the system.
- `-w WORKDIR`: Specifies the working directory, where the images and containers are stored. Check [state information](../StateInformation.md).
- `-H SOCKET_PATH`: Path of the control socket. The default is `/tmp/ocre.sock`, or `/run/ocre/ocre.sock` in the package.
- `-G GROUP`: The members of this group can also connect to the control socket. Without this option, only the user that runs the daemon and root can do it.
- `-P PID_FILE`: Write the process ID of the daemon to this file, and remove it at the end. Without this option, there is no such file. It is for systems without systemd, where a script starts and stops the daemon.
- `-l LOG_FILE`: Append the messages of the daemon to this file. By default, they go to the standard error. If the daemon does not start, the reason is still in the standard error.
- `-h`: Show the options.

To rotate the log file, rename it and send a `SIGHUP` to the daemon, which then creates a new one. This does not disturb the containers. Without the `-l` option, `SIGHUP` terminates the daemon.

The output of the containers is not in this file. Check [below](#input-and-output-of-the-containers).

The daemon does not start if the working directory, the control socket, or the PID file are in use by another daemon. To run more than one, give each one its own `-w` and `-H`.

The client only trusts a daemon that is run by the same user or by root. Anybody can create a socket in a directory like `/tmp`, and would get the input and output of who connects to it by mistake. The exception is `/run/ocre/ocre.sock`, the socket of the [package](../Packages.md): there, the client also trusts the user that owns `/run/ocre`, because only root can create this directory.

If the control socket is not the default, the client needs to know about it, either from the `-H` option, which must come first, or from the `OCRE_SOCKET` environment variable:

```sh
./src/programs/daemon/ocre -H /run/ocre.sock ps
OCRE_SOCKET=/run/ocre.sock ./src/programs/daemon/ocre ps
```

Whoever can connect to the control socket can run containers and mount directories with the permissions of the daemon. For this reason, only the user that runs the daemon and root can connect to it, unless there is a group for it. The daemon does not check who connects: the system does it, with the permissions of the socket. The [package](../Packages.md#security-of-the-daemon) has a user and a group only for this.

## Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the client that starts it. So it is possible to use pipes and redirections:

```sh
echo hello | ./src/programs/daemon/ocre run cat.wasm > output.txt
```

If this client is interrupted, for example with Ctrl-C, the container is killed.

A detached container has no input, unless it was created with `-i`, and its output only goes to its log. Use [`ocre attach`](../cli/commands.md#container-attach) to connect to it. There, Ctrl-X and then D leaves it running, and Ctrl-C kills it. Use [`ocre logs`](../cli/commands.md#container-logs) to see it. The output of the other containers is also in their logs.

The supervisor of the container receives its output, and writes it to the log and to where it should go. If this is a terminal, or only the log, then the container also writes to a terminal, so each line appears immediately. Otherwise it is a pipe, and many programs only write when they have a large block, or when they exit. If nobody reads the output, for example because the connection to the terminal is lost, the container waits, but `ocre ps`, `ocre stop` and `ocre kill` still work.

## Client library

The client is built with the `OcreClient` library, which implements the same API as the Ocre Library, but forwards everything to the daemon. The differences are:

- `ocre_initialize()` ignores the custom runtime engines, and `ocre_create_context()` ignores the working directory. Both are defined by the daemon. The control socket is defined by the `OCRE_SOCKET` environment variable.
- The [reason of a failure](../EmbeddingOcre.md#why-something-failed) comes from the daemon. If it is not running, or refuses the connection, this is the reason.
- `ocre_destroy_context()` does not remove the containers. They are kept until they are removed.
- `struct ocre_container_args` can have file descriptors for the standard streams, but these are only sent to the daemon in `ocre_container_start()`. Keep them open until then. If they are set, they are also used for detached containers.
- `ocre_container_attach()` returns -1 if the thread gets `SIGTERM`, `SIGHUP` or `SIGINT`. The handlers that the program has for other signals run after it returns.

## Protocol

The messages between the client and the daemon are described in the [daemon protocol](../DaemonProtocol.md). You can also use it from another language. If the client and the daemon do not speak the same version of the protocol, the requests are refused, and the message names both versions.
