<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemonless

In this program, the `ocre` command line manages the containers by itself: there is no daemon. The containers are managed with the commands described in the [Ocre CLI](../OcreCli.md) documentation. Each container runs in its own process.

It is only available on Linux. To run all the containers in a single process instead, check the [daemon](daemon.md). On Zephyr, the same commands are in the [firmware](../samples/firmware.md) sample.

The build preloads the following images, but does not start them:

- `blinky.wasm`
- `filesystem-full.wasm`
- `filesystem.wasm`
- `hello-world.wasm`
- `publisher.wasm`
- `subscriber.wasm`
- `webserver-complex.wasm`
- `webserver.wasm`

They can be customized. Check the [Linux Build System](../BuildSystemLinux.md) documentation.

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

The commands are the ones described in the [Ocre CLI](../OcreCli.md) documentation. Just replace `ocre` with `./src/programs/daemonless/ocre`. The exception is the `ocre:api` capability. It is refused, because it needs all the containers to be in the same process. Images that depend on it, like `blinky.wasm`, need the [daemon](daemon.md).

### How it works

The containers are in the working directory, so all the `ocre` commands that use the same one see the same containers. They exist until they are removed with `ocre rm`, even if the system restarts. Use `ocre run --rm` for a container that is removed when it exits. Check [state information](../StateInformation.md) for the files.

When a container starts, `ocre` forks a process that runs only this container. It exits when the container exits, and saves the exit status.

While the container runs, its process listens on a control socket, `containers/<name>/ctl` in the working directory. `ocre kill`, `ocre stop`, `ocre pause` and `ocre unpause` send a request to it, with the same protocol used by the [daemon](daemon.md). These commands act on the container, not on the process. Currently, WAMR can only kill a container. For the others, `ocre` says that it is not supported, and the container keeps running.

A signal acts on the process instead:

- `SIGTERM`, for example when the system shuts down, kills the container, saves its state and exits. So do `SIGINT`, `SIGHUP` and `SIGQUIT`, unless they were ignored when the container was started.
- `SIGKILL` ends the process immediately, so nothing can be saved. The container is shown as stopped, as if it was killed (`ocre wait` prints 137), and can be started again. It is not removed, even with `--rm`. It is the same if the process crashes, or if the system restarts.

The path of a socket can only have up to 107 characters in Linux, so the length of the name of a container is limited. With `/var/lib/ocre` as the working directory, it can have up to 78 characters. It can have fewer if the path of the working directory is longer. If the name is too long, `ocre create` and `ocre run` fail, and say how long it can be. The path is used as it was specified in `-w`, so a relative one can help.

The working directory cannot be in use by a daemon at the same time. The daemon does not see the containers of this program, but it does not remove them either.

### Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the command that starts it. If this command is interrupted, for example with Ctrl-C, the container is killed.

A detached container has no input.

The output of every container, detached or not, is also saved. Use `ocre logs` to see it, and `ocre logs -f` to follow it. The container writes to a terminal if the command has one, or if it is detached, so most programs write each line immediately. If the output is redirected to a file or to a pipe, they usually write it in large blocks.
