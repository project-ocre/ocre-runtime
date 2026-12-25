<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Install Ocre on Linux

There are packages of Ocre for x86-64 and 64-bit Arm:

| Distribution | Package |
|--------------|---------|
| Debian 12 or newer, Ubuntu 22.04 or newer, Raspberry Pi OS (64-bit) based on Debian 12 or newer | `.deb` |
| Fedora 44 or newer | `.rpm` |

There are two packages, and both have the `ocre` command. Only one of them can be installed:

| Package | What runs | Service |
|---------|-----------|---------|
| `ocre-daemonless` | Only the containers. Check [daemonless](programs/daemonless.md) | `ocre.service`, which starts the containers when the system starts |
| `ocre-daemon` | The containers, and the `ocred` daemon that controls them. Check [daemon](programs/daemon.md) | `ocred.service` |

If you do not know which one, use `ocre-daemonless`. The commands are the same, and it is possible to [change later](#change-to-the-other-package).

## Install

[Build the packages](#build-the-packages) first, because there is no repository with them yet. Then, in Debian, Ubuntu and Raspberry Pi OS:

```sh
sudo apt install ./ocre-daemonless_0.9.0-1_arm64.deb
```

In Fedora, the services are not started when they are installed, so also enable it:

```sh
sudo dnf install ./ocre-daemonless-0.9.0-1.fc44.x86_64.rpm
sudo systemctl enable --now ocre.service
```

For the daemon, the service is `ocred.service`.

## Use

Only root can use the containers of the system, so all the commands need `sudo`:

```sh
sudo ocre pull https://example.com/hello.wasm
sudo ocre run -d -n hello --restart always hello.wasm
sudo ocre ps
sudo ocre logs hello
```

With `--restart always` or `--restart unless-stopped`, the container also [starts when the system starts](OcreCli.md#start-at-boot). Check `man ocre`, or the [Ocre CLI](OcreCli.md) documentation, for all the commands.

The messages of the service, and which containers it has started, are in the journal of the system:

```sh
sudo journalctl -u ocre.service
```

## Who can use it

A container can get any directory of the system with `-v`, with the permissions of who runs Ocre. So whoever can start a container of root can also read and change every file. For this reason, only root can use the working directory `/var/lib/ocre`, and the control socket of the daemon. There is no group for this, unlike in Docker, because its members would be the same as root.

To allow it to somebody, use the configuration of `sudo`.

A user can also have their own containers, which only have the permissions of this user, and do not need `sudo`:

- With `ocre-daemonless`, use another working directory. It is created if it does not exist, but not its parent:

  ```sh
  ocre -w ~/ocre pull https://example.com/hello.wasm
  ocre -w ~/ocre run hello.wasm
  ```

- With `ocre-daemon`, run another daemon, with its own paths:

  ```sh
  ocred -w ~/ocre -H "$XDG_RUNTIME_DIR/ocre.sock" -P "$XDG_RUNTIME_DIR/ocred.pid" &
  export OCRE_SOCKET="$XDG_RUNTIME_DIR/ocre.sock"
  ocre pull https://example.com/hello.wasm
  ```

The services do not start these containers when the system starts.

## Files

| Path | What it is |
|------|------------|
| `/var/lib/ocre` | [Images, containers and volumes](StateInformation.md). Only root can see them |
| `/var/lib/ocre/images` | The images. `ocre pull` writes them here. You can also copy a `.wasm` file to it |
| `/run/ocre/ocre.sock` | Control socket. Only in `ocre-daemon` |
| `/run/ocre/ocred.pid` | Process ID of the daemon. Only in `ocre-daemon` |

## Update

An update is like a restart of the system: all the containers are stopped, and the ones with the restart policies `always` and `unless-stopped` start again with the new version. Start the others with `ocre start`.

If the service is disabled, the update does not touch the containers. They continue with the old version until they are stopped, and it is possible that the new `ocre` command cannot control them. To stop them, use `sudo ocre shutdown` with `ocre-daemonless`.

## Change to the other package

Install it, and the first one is removed. In Fedora, add the option `--allowerasing`, and enable the new service. The images, the containers and the volumes are still there, because both packages keep them in the same way.

## Remove

```sh
sudo apt remove ocre-daemonless
```

or, in Fedora:

```sh
sudo dnf remove ocre-daemonless
```

This stops all the containers. The files in `/var/lib/ocre` are never removed, also not with `apt purge`, because the volumes can have your data. If you do not need them anymore:

```sh
sudo rm -r /var/lib/ocre
```

## Build the packages

This needs Docker, and the submodules of the repository:

```sh
git submodule update --init --recursive
packages/build.sh deb
packages/build.sh rpm
```

The packages are in `build/packages`, each one with its [SBOM](Sbom.md), which lists what is in it. They are for the processor of your computer. For another one, add for example `linux/arm64`.

The build is in the oldest distribution that is supported, so the packages also work in the newer ones. To test them, check [Package tests](tests/PackageTests.md).

### Without a package

It is also possible to install the programs from a build:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DOCRE_SYSTEM_PATHS=ON
cmake --build build
sudo cmake --install build --component daemonless
sudo systemctl enable --now ocre.service
```

The components are `daemon` and `daemonless`. `make install` does not include any of them, because it is for the Ocre Library.
