<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemonless

In this program, the `ocre` command line manages the containers by itself: there is no daemon. The containers are managed with the commands described in the [Ocre CLI](../cli/commands.md) documentation. Each container runs in its own process, with another one that supervises it.

It is only available on Linux. The [daemon](daemon.md) is another way to use Ocre, with a program that is always running. [Daemon or daemonless](../Packages.md#daemon-or-daemonless) compares them, to choose one. On Zephyr and NuttX, the same commands are in the [firmware](../samples/firmware.md) sample.

This page is for who builds the program from the source, or wants to know how it works. The short reference, which is also its manual page, is in [`ocre` without a daemon](../cli/daemonless.md).

The build does not include any images. Download them with [`ocre pull`](../cli/commands.md), or choose images to [add in the build](../BuildSystemLinux.md#images).

To install it, use the [`ocre-daemonless` package](../Packages.md), where each user has a working directory in `~/.local/share/ocre`. This page describes a build from the source.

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

Note that this command should be run from the build directory (i.e. the directory that contains files in the relative path `./src/ocre/var/lib/ocre/images/`), unless there is [another working directory](#working-directory).

The commands are the ones described in the [Ocre CLI](../cli/commands.md) documentation. Just replace `ocre` with `./src/programs/daemonless/ocre`.

### Working directory

The first of these that is there decides which working directory all the commands use, also `ocre boot` and `ocre shutdown`:

1. The option `-w WORKDIR`, which must come first: `ocre -w ./other ps`
2. The environment variable `OCRE_WORKDIR`, if it is not empty
3. The default: `./src/ocre/var/lib/ocre` in a build from the source. In the package, it is `~/.local/share/ocre`, or `$XDG_DATA_HOME/ocre` if this variable is set

It is created if it does not exist, but not its parent directory. Only the parents of the default one in the package are also created.

`sudo` normally removes `OCRE_WORKDIR` from the environment. Use `-w` there. The containers do not get this variable.

### How it works

The containers are in the working directory, so all the `ocre` commands that use the same one see the same containers. They exist until they are removed with `ocre rm`, even if the system restarts. Use `ocre run --rm` for a container that is removed when it exits. Check [state information](../StateInformation.md) for the files.

When a container starts, `ocre` leaves two processes running: the **process of the container**, and its **supervisor**. The [architecture](../Architecture.md#on-linux) explains what each one does, and why there are two. If the supervisor ends, so does the container.

While the container runs, its supervisor listens on a control socket, `containers/<name>/ctl` in the working directory. It serves the requests of the [protocol](../DaemonProtocol.md), but only for its own container. If the container is not running, there are no processes, and `ocre` finds everything in the files of the container.

`ocre kill`, `ocre stop`, `ocre pause` and `ocre unpause` act on the container. `ocre kill` ends its process immediately, also if the runtime engine does not react anymore. `ocre pause` suspends this process, and `ocre unpause` continues it. `ocre stop` sends `SIGTERM` to the process, which gives it to the container.

The working directory cannot be in use by a daemon at the same time.

If `ocre` runs inside of a container of Docker or Podman, start that one with the `--init` option. Otherwise, there is nobody to collect the processes that end, and they stay as zombies. The [OCI image](../OciImage.md) of Ocre does not need this, because it has the daemon.

### Signals of the operating system

Use the commands of `ocre` to control a container. But other programs can also send signals to the processes, and the system does this when it shuts down:

| Process | Signal | What happens |
| ------- | ------ | ------------ |
| Supervisor | `SIGTERM`, `SIGINT` | It asks the container to end, as [`ocre stop`](../cli/commands.md#container-stop) does, so the container gets an [emulated `SIGTERM`](../WritingContainers.md#stop). After 10 seconds, it kills the container. It saves the exit status and exits. The container only starts again [at boot](#start-at-boot). |
| Supervisor | `SIGKILL` | The container ends immediately, and nothing can be saved. It is shown as `EXITED`, `ocre wait` prints 137, and it can be started again. With `--rm`, the next `ocre` command removes it. It is the same if the system loses its power. |
| Container | `SIGTERM` | The container gets the emulated `SIGTERM`, but there is no time limit, and its restart policy can start it again. |
| Container | `SIGKILL` | The container ends immediately. Its supervisor saves this, and its restart policy can start it again. |

If both processes get `SIGTERM`, as when the system shuts down, the container only gets it once.

### Restart policy

If a container has a [restart policy](../cli/commands.md#container-create), the supervisor starts the container again if the policy says so. While it waits for this, it is the only process of the container.

### Start at boot

After the system has started, there is no program that could start the containers. Two commands are for the system, and not for the user:

- `ocre boot` starts the containers that [should start at boot](../cli/commands.md#start-at-boot), and does nothing with the ones that are already running. It tells which ones it starts. If one of them fails, it starts the others anyway, and the command fails.
- `ocre shutdown` stops all the containers, and waits until this is done. They can finish their work first, as with [`ocre stop`](../cli/commands.md#container-stop), and are killed after 10 seconds. The next `ocre boot` still knows which ones should run. This is the difference to `ocre stop`.

Run `ocre boot` once when the system starts, for example with a service of systemd. The [package](../Packages.md#start-with-the-system) has one, which the administrator enables for each user. `ocre shutdown` is optional, because the supervisors do the same when the system sends them `SIGTERM`.

### Input and output of the containers

The standard input, output and error of a container that is not detached are the ones of the command that starts it. If this command is interrupted, for example with Ctrl-C, the container is killed.

A detached container has no input, unless it was created with `-i`, and its output only goes to its log. Use [`ocre attach`](../cli/commands.md#container-attach) to connect to it. There, Ctrl-X and then D leaves it running, and Ctrl-C kills it. Use [`ocre logs`](../cli/commands.md#container-logs) to see it. The output of the other containers is also in their logs.

The supervisor of the container receives its output, and writes it to the log and to where it should go. If this is a terminal, or only the log, then the container also writes to a terminal, so each line appears immediately. Otherwise it is a pipe, and many programs only write when they have a large block, or when they exit. If nobody reads the output, for example because the connection to the terminal is lost, the container waits, but `ocre ps`, `ocre stop` and `ocre kill` still work.
