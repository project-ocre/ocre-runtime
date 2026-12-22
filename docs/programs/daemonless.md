<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemonless

In this program, Ocre runs inside the `ocre` command line itself: there is no daemon. The containers are managed with the commands described in the [Ocre CLI](../OcreCli.md) documentation.

It is only available on Linux. To run the containers in a daemon instead, check the [daemon](daemon.md). On Zephyr, the same commands are in the [firmware](../samples/firmware.md) sample.

## Building and running

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Get Started with Linux](../GetStartedLinux.md) guide.

It is part of the main library build. From a build directory:

```sh
cmake ..
make
./src/programs/daemonless/ocre ps
```

Each `ocre` command creates its own Ocre context and exits when it is done. The state is not shared between commands yet: containers only exist while the command that created them runs, so `ocre run` works, but a detached container ends with the command. Sharing the state through the working directory, like Podman does, is in progress.

To keep containers running in the background, use the [daemon](daemon.md).

The images that are in the working directory after the build can be customized. Check the [Linux Build System](../BuildSystemLinux.md) documentation.
