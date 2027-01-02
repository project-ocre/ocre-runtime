<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemonless for Linux

In this mode, there is only the [`ocre`](../cli/ocre.md) command, and no program that is always running. Each command does its work itself, and ends. Only on Linux.

## When to use it

- On a computer where each user has their own containers.
- To try Ocre: it is ready after it is installed, and there is nothing to start.

The [daemon](daemon.md) is the other mode with this command. [Daemon or daemonless](../Packages.md#daemon-or-daemonless) compares them.

To get it, install the [`ocre-daemonless` package](../Packages.md#without-a-daemon), where each user has a working directory in `~/.local/share/ocre`.

## How it works

The containers are in the working directory, so all the `ocre` commands that use the same one see the same containers. They exist until they are removed with `ocre rm`, even if the system restarts. Use `ocre run --rm` for a container that is removed when it exits. Check [state information](../../how-it-works/StateInformation.md) for the files.

When a container starts, `ocre` leaves two processes running: the **process of the container**, and its **supervisor**. The [architecture](../../how-it-works/Architecture.md#on-linux) explains what each one does, and why there are two. If the supervisor ends, so does the container.

While the container runs, its supervisor listens on a control socket, `containers/<name>/ctl` in the working directory. It serves the requests of the [control protocol](../../how-it-works/ControlProtocol.md), but only for its own container. If the container is not running, there are no processes, and `ocre` finds everything in the files of the container.

`ocre kill`, `ocre stop`, `ocre pause` and `ocre unpause` act on the container. `ocre kill` ends its process immediately, also if the runtime engine does not react anymore. `ocre pause` suspends this process, and `ocre unpause` continues it. `ocre stop` sends `SIGTERM` to the process, which gives it to the container.

### Restart policy

If a container has a [restart policy](../cli/ocre.md#ocre-container-create), the supervisor starts the container again if the policy says so. While it waits for this, it is the only process of the container.

## Working directory

The first of these that is there decides which working directory all the commands use, also `ocre boot` and `ocre shutdown`:

1. The option `-w WORKDIR`, which must come first: `ocre -w ./other ps`
2. The environment variable `OCRE_WORKDIR`, if it is not empty
3. The default: `./src/ocre/var/lib/ocre` in a build from the source. In the package, it is `~/.local/share/ocre`, or `$XDG_DATA_HOME/ocre` if this variable is set

If the directory does not exist, Ocre creates it. The directory above it must exist, except for the default of the package: there, Ocre creates all of them.

The settings of the [registries](../Images.md#certificates-mirrors-and-http) and the [trusted keys](../SignedImages.md#trust-a-key) are in `/etc/ocre`, or in `./src/ocre/etc/ocre` in a build from the source.

`sudo` normally removes `OCRE_WORKDIR` from the environment. Use `-w` there. The containers do not get this variable.

## Signals of the operating system

Use the commands of `ocre` to control a container. But other programs can also send signals to the processes, and the system does this when it shuts down:

| Process | Signal | What happens |
| ------- | ------ | ------------ |
| Supervisor | `SIGTERM`, `SIGINT` | It asks the container to end, as [`ocre stop`](../cli/ocre.md#ocre-container-stop) does, so the container gets an [emulated `SIGTERM`](../../containers/WritingContainers.md#stop). After 10 seconds, it kills the container. It saves the exit status and exits. The container only starts again [at boot](#start-at-boot). |
| Supervisor | `SIGKILL` | The container ends immediately, and nothing can be saved. It is shown as `EXITED`, `ocre wait` prints 137, and it can be started again. With `--rm`, the next `ocre` command removes it. It is the same if the system loses its power. |
| Container | `SIGTERM` | The container gets the emulated `SIGTERM`, but there is no time limit, and its restart policy can start it again. |
| Container | `SIGKILL` | The container ends immediately. Its supervisor saves this, and its restart policy can start it again. |

If both processes get `SIGTERM`, as when the system shuts down, the container only gets it once.

## Start at boot

After the system has started, there is no program that could start the containers. So two commands are for the system, and not for the user: [`ocre boot`](../cli/ocre.md#ocre-boot) starts the containers that should run, and [`ocre shutdown`](../cli/ocre.md#ocre-shutdown) stops all of them. The difference to `ocre stop` is that the next `ocre boot` still knows which ones should run.

Run `ocre boot` once when the system starts, for example with a service of systemd. The [package](../Packages.md#start-with-the-system) has one, which the administrator enables for each user. `ocre shutdown` is optional, because the supervisors do the same when the system sends them `SIGTERM`.

## Input and output of the containers

They work [as with the daemon](daemon.md#input-and-output-of-the-containers), and so does [Ctrl-C](daemon.md#ctrl-c).

## Limits

- A user only sees their own containers, and the ones of nobody else.
- No container starts at boot, unless the administrator enables the service for this user.
- The working directory cannot be in use by a daemon at the same time.
- If `ocre` runs inside of a container of Docker or Podman, start that one with the `--init` option. Otherwise, there is nobody to collect the processes that end, and they stay as zombies. The [OCI image with Ocre](../OciImage.md) does not need this, because it has the daemon.

## Build it from the source

Make sure you are using the [Devcontainer](../../building/Devcontainers.md) or have the necessary
tools for Linux described in the [Building for Linux](../../building/Linux.md) guide.

It is a part of the normal build. From the root of the repository, or from anywhere else, create a build directory:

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

```sh
./src/programs/daemonless/ocre ps
```

Note that this command should be run from the build directory (i.e. the directory that contains `./src/ocre/var/lib/ocre/`), unless there is [another working directory](#working-directory).

The commands are the ones in the page of [`ocre`](../cli/ocre.md). Just replace `ocre` with `./src/programs/daemonless/ocre`.

The build does not include any images. `ocre run` downloads the ones that have a [full name](../Images.md#full-names-and-local-names). You can also [load them from a file](../Images.md#load-an-image-from-a-file), or choose images to [add in the build](../../building/Linux.md#images).
