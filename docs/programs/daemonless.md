<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemonless

In this program, the `ocre` command line manages the containers by itself: there is no daemon. The containers are managed with the commands described in the [Ocre CLI](../OcreCli.md) documentation. Each container runs in its own process.

It is only available on Linux. The [daemon](daemon.md) runs the containers in the same way, but a program that is always running controls them. On Zephyr, the same commands are in the [firmware](../samples/firmware.md) sample.

The build does not include any images. Download them with [`ocre pull`](../OcreCli.md), or choose images to [add in the build](../BuildSystemLinux.md#images).

## Building and running

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Get Started with Linux](../GetStartedLinux.md) guide.

### Building

It is part of the main library build. From the root of the repository, or from anywhere else, create a build directory:

```sh
mkdir build
cd build
```

Configure and build. Make sure `..` points to the root of the ocre-runtime source tree:

```sh
cmake ..
make
```

### Running

```sh
./src/programs/daemonless/ocre ps
```

Note that this command should be run from the build directory (i.e. the directory that contains files in the relative path `./src/ocre/var/lib/ocre/images/`), unless another working directory is specified with the `-w WORKDIR` option, which must come first.

The commands are the ones described in the [Ocre CLI](../OcreCli.md) documentation. Just replace `ocre` with `./src/programs/daemonless/ocre`. The exception is the `ocre:api` capability. It is refused, because it needs all the containers to be in the same process. Images that depend on it, like `blinky.wasm`, need a program that uses the Ocre Library, like the [demo](../samples/demo.md) sample.

### How it works

The containers are in the working directory, so all the `ocre` commands that use the same one see the same containers. They exist until they are removed with `ocre rm`, even if the system restarts. Use `ocre run --rm` for a container that is removed when it exits. Check [state information](../StateInformation.md) for the files.

When a container starts, `ocre` forks a process that runs only this container. It exits when the container exits, and saves the exit status.

While the container runs, its process listens on a control socket, `containers/<name>/ctl` in the working directory. It serves the requests of the [protocol](../DaemonProtocol.md), but only for its own container. If the container is not running, there is no process, and `ocre` finds everything in the files of the container.

`ocre kill`, `ocre stop`, `ocre pause` and `ocre unpause` act on the container, not on the process. Currently, the runtime engine can only kill a container. The others fail, and the container keeps running.

A signal acts on the process instead:

- `SIGTERM`, for example when the system shuts down, kills the container, saves its exit status and exits. So does `SIGINT`.
- `SIGHUP` opens the `log` file again, in case it was renamed.
- `SIGKILL` ends the process immediately, so nothing can be saved. The container is shown as stopped, as if it was killed (`ocre wait` prints 137), and can be started again. With `--rm`, the next `ocre` command removes it. It is the same if the process crashes, or if the system restarts.

The working directory cannot be in use by a daemon at the same time. But the daemon can be started later in the same directory, even if there are containers running: from then on, it controls them.

If `ocre` runs inside of a container of Docker or Podman, start that one with the `--init` option. Otherwise, there is nobody to collect the processes that end, and they stay as zombies.

### Restart policy

If a container has a [restart policy](../OcreCli.md#container-create), `ocre start` leaves another process running, the supervisor. It waits until the process of the container ends, for whatever reason, and starts the container again if the policy says so. It does not have the runtime engine, so it is small, and it cannot crash together with the container.

`ocre kill` and `ocre rm` also end the supervisor, at the latest one second later. If the supervisor itself is killed, the container keeps running, but does not start again.

### Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the command that starts it. If this command is interrupted, for example with Ctrl-C, the container is killed.

A detached container has no input, and its output goes to the `log` file in its directory. This file is emptied when the user starts the container, and removed with the container.
