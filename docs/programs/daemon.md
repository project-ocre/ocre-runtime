<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon

The `ocred` daemon runs the containers, and the `ocre` command line controls it through a UNIX domain socket. It is only available on Linux. To run Ocre without a daemon, check the [daemonless](daemonless.md) program.

The command line without a daemon is a different program with the same name and the same commands.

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

The commands are the ones described in the [Ocre CLI](../OcreCli.md) documentation. Just replace `ocre` with `./src/programs/daemon/ocre`.

To stop the daemon, press Ctrl-C or send a `SIGTERM` to it. This kills all the running containers. If they do not exit in 5 seconds, the daemon exits anyway.

## Daemon options

- `-v`: Enable verbose logging.
- `-w WORKDIR`: Specifies the working directory, where the images and containers are stored. Check [state information](../StateInformation.md).
- `-H SOCKET_PATH`: Path of the control socket. The default is `/tmp/ocre.sock`.
- `-P PID_FILE`: Path of the PID file. The default is `ocre.pid` in the current directory.
- `-l LOG_FILE`: Append the messages of the daemon to this file. By default, they go to the standard error. If the daemon does not start, the reason is still in the standard error.

To rotate the log file, rename it and send a `SIGHUP` to the daemon, which then creates a new one. This does not disturb the containers. Without the `-l` option, `SIGHUP` terminates the daemon.

The output of the containers is not in this file. Check [below](#input-and-output-of-the-containers).

The daemon does not start if the working directory, the control socket, or the PID file are in use by another daemon. To run more than one, specify different paths with all three options: `-w`, `-H`, and `-P`.

The client only trusts a daemon that is run by the same user or by root.

If the control socket is not the default, the client needs to know about it, either from the `-H` option, which must come first, or from the `OCRE_SOCKET` environment variable:

```sh
./src/programs/daemon/ocre -H /run/ocre.sock ps
OCRE_SOCKET=/run/ocre.sock ./src/programs/daemon/ocre ps
```

Whoever can connect to the control socket can run containers and mount directories with the permissions of the daemon. For this reason, only the user that runs the daemon can connect to it.

## Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the client that starts it. So it is possible to use pipes and redirections:

```sh
echo hello | ./src/programs/daemon/ocre run cat.wasm > output.txt
```

If this client is interrupted, for example with Ctrl-C, the container is killed.

A detached container has no input.

The daemon also saves the output of every container, detached or not. Use `ocre logs` to see it, and `ocre logs -f` to follow it. The container writes to a terminal if the client has one, or if it is detached, so most programs write each line immediately. If the output is redirected to a file or to a pipe, they usually write it in large blocks.

## Client library

The client is built with the `OcreClient` library, which implements the same API as the Ocre Library, but forwards everything to the daemon. The differences are:

- `ocre_initialize()` ignores the custom runtimes, and `ocre_create_context()` ignores the working directory. Both are defined by the daemon. The control socket is defined by the `OCRE_SOCKET` environment variable.
- `ocre_destroy_context()` does not remove the containers. They are kept in the daemon until they are removed or the daemon exits.
- `ocre_context_create_container()` can automatically remove detached containers. The pointer to a container that was removed can still be used, but all the operations on it fail.
- `ocre_context_create_container()` accepts file descriptors for the standard streams, but these are only sent to the daemon in `ocre_container_start()`. Keep them open until then. If they are set, they are also used for detached containers, and what is written to them is not in the logs.
- `ocre_container_logs()` reads the logs from the working directory of the daemon, so the client needs to have access to it.

## Protocol

The messages between the client and the daemon are described in the [daemon protocol](../DaemonProtocol.md). The client and the daemon must be from the same version. Otherwise, the requests are refused.
