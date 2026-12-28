<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Install on Linux

There are packages of Ocre for x86-64 and 64-bit Arm:

| Distribution | Package |
|--------------|---------|
| Debian 12 or newer, Ubuntu 22.04 or newer, Raspberry Pi OS (64-bit) based on Debian 12 or newer | `.deb` |
| Fedora 44 or newer | `.rpm` |

There are two packages, `ocre-daemonless` and `ocre-daemon`. They are two different ways to use Ocre, so choose one. Both have the `ocre` command, so only one of them can be installed.

## Daemon or daemonless

| | `ocre-daemonless` | `ocre-daemon` |
|---|---|---|
| Whose containers are they | Each user has their own, also root | There is one set of containers for the whole computer |
| Who can use them | Only this user | Root, and the members of the group `ocre` |
| As which user they run | The one who starts them | `ocre`, a user of the system that can do almost nothing else |
| What always runs | Nothing, only the containers | The `ocred` daemon, and the containers |
| What `-v` can use | The directories that the user can read | The directories that the user `ocre` can read |
| Where the files are | `~/.local/share/ocre` | `/var/lib/ocre` |
| To use another one | `ocre -w WORKDIR` or `OCRE_WORKDIR` | `ocre -H ADDRESS` or `OCRE_SOCKET`, for another daemon |
| Start with the system | For the users that the administrator [chooses](#start-with-the-system) | Always, unless the service is disabled |

If you do not know which one, use `ocre-daemonless`: it is ready after it is installed, and each user is separate from the others. The daemon is better for a device where several people or programs control the same containers.

The commands are the same in both. Check [daemonless](modes/daemonless.md) and [daemon](modes/daemon.md) for how they work.

## Install

Download the package for your distribution and processor from the [last release](https://github.com/project-ocre/ocre-runtime/releases/latest), or [build it](#build-the-packages). They are not in the repositories of the distributions. Then go to the directory where it is.

### Without a daemon

In Debian, Ubuntu and Raspberry Pi OS:

```sh
sudo apt install ./ocre-daemonless_*.deb
```

In Fedora:

```sh
sudo dnf install ./ocre-daemonless-*.rpm
```

Check that it works, without `sudo`:

```sh
ocre ps
```

### With the daemon

1. Install the package. In Debian, Ubuntu and Raspberry Pi OS, this also starts the daemon:

   ```sh
   sudo apt install ./ocre-daemon_*.deb
   ```

   In Fedora, a service is not started when it is installed, so also enable it:

   ```sh
   sudo dnf install ./ocre-daemon-*.rpm
   sudo systemctl enable --now ocred.service
   ```

2. Add yourself to the group `ocre`:

   ```sh
   sudo usermod -aG ocre "$USER"
   ```

   Who is in this group can control all the containers, and use every file that the user `ocre` can. Check the [security of the daemon](#security-of-the-daemon).

3. Log out and log in again. To use the group only in this terminal, without this, run `newgrp ocre`. In Ubuntu 26.04, this command is in the package `util-linux-extra`.

4. Check that it works, without `sudo`:

   ```sh
   ocre ps
   ```

## Use

```sh
ocre run -d -n hello ghcr.io/project-ocre/ocre-runtime/samples/hello-world:0.9
ocre ps
ocre logs hello
```

This downloads an image from our registry, and runs it. [Images](Images.md) explains where else images come from.

Do not use `sudo` for this. With `ocre-daemonless`, `sudo ocre` shows the containers of root, and not yours.

Check `man ocre`, or the page of [`ocre`](cli/ocre.md), for all the commands.

The packages have these manual pages. They are made from this documentation, so they say the same:

| Page | What it is |
|------|------------|
| `man ocre` | [The command line](cli/ocre.md), with what this package has |
| `man ocred` | [The daemon](cli/ocred.md). Only in `ocre-daemon` |
| `man ocre-vfs` | [Using virtual files](vfs/README.md), with the option `-D` |
| `man ocre-vfs-mounting` | [How to write the option `-D`](vfs/Mounting.md) |
| `man ocre-vfs-timer`, and so on | One page for each [driver](vfs/README.md#the-drivers) that works on Linux |

## Start with the system

With `--restart always` or `--restart unless-stopped`, a container also [starts when the system starts](cli/ocre.md#start-at-boot).

With `ocre-daemon`, there is nothing else to do. With `ocre-daemonless`, the administrator chooses for which users this is, for example for Alice and for root:

```sh
sudo systemctl enable --now ocre@alice.service
sudo systemctl enable --now ocre@root.service
```

The service starts the containers of this user before anybody logs in, and stops them when the system shuts down. It uses `~/.local/share/ocre`. If the user has another `XDG_DATA_HOME`, add it to the service with `sudo systemctl edit ocre@alice.service`.

The messages of the service, and which containers it has started, are in the journal of the system:

```sh
sudo journalctl -u ocre@alice.service
sudo journalctl -u ocred.service
```

## Mount a directory

A container only has the permissions of the user that runs it. If this user cannot read the directory of `-v`, the container is not created, or not started:

```text
The user 'ocre' cannot read '/home/alice/data'
```

With `ocre-daemonless`, this is your own user. With `ocre-daemon`, it is always `ocre`, and not the one who types the command. The home directories are usually closed for it. There are two solutions:

- Use a directory outside of the home directories, which belongs to `ocre`. The container can also write there:

  ```sh
  sudo install -d -o ocre -g ocre /srv/data
  ocre run -v /srv/data:/data my-image
  ```

- Give `ocre` the permission for only this directory. It also needs to enter all the directories above it:

  ```sh
  setfacl -m u:ocre:x /home/alice
  setfacl -R -m u:ocre:rwX /home/alice/data
  ```

If the user can read the directory but not write to it, the container starts, and gets an error when it writes.

## Security of the daemon

Whoever is in the group `ocre` controls all the containers of the daemon, also the ones of the others: start, stop and remove them, read their output, and mount every directory that the user `ocre` can read. This includes `/var/lib/ocre`, with the environment variables of all the containers. But it does not give the permissions of root, unlike the group of Docker. Everybody else cannot connect to the control socket.

The containers and the daemon get the terminal, or the files, that the `ocre` command has as its input and output. So only use the daemon if you trust the members of the group.

The daemon cannot use the ports below 1024 or the devices of the computer. The administrator can allow this:

- For the ports, run `sudo systemctl edit ocred.service` and add:

  ```ini
  [Service]
  AmbientCapabilities=CAP_NET_BIND_SERVICE
  ```

- For the devices, add the user `ocre` to their group, for example `dialout` for the serial ports: `sudo usermod -aG dialout ocre`.

- For the [pins](vfs/drivers/gpio.md#names-and-ports-on-linux), the group is `gpio` on Raspberry Pi OS. Other systems can have none, and only root can use the pins. Then create the group `gpio`, and give it the devices, in the file `/etc/udev/rules.d/60-gpio.rules`:

  ```
  SUBSYSTEM=="gpio", KERNEL=="gpiochip*", GROUP="gpio", MODE="0660"
  ```

  Run `sudo groupadd --system gpio` before, and `sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=gpio` after it. For the [registers](vfs/drivers/mmio.md#where-the-registers-come-from-on-linux) of a UIO device, this is the same with `SUBSYSTEM=="uio"` and `KERNEL=="uio*"`.

Then run `sudo systemctl restart ocred.service`. This is for all the containers of the daemon.

To control the daemon from another computer, use [SSH, or a key](RemoteControl.md).

To only allow images that somebody has signed, add the [trusted keys](Images.md#only-run-signed-images).

The daemon downloads the images, also for `ocre run` and `ocre load URL`. If it needs a proxy, add it in the same way: `Environment=https_proxy=http://proxy.example.com:3128`. To [trust other certificates](cli/ocre.md#trust-other-certificates-on-linux), add `Environment=SSL_CERT_FILE=/etc/ocre/ca.pem`. The user `ocre` has to be able to read this file.

## Files

| Path | What it is |
|------|------------|
| `~/.local/share/ocre` | With `ocre-daemonless`: [images, containers and volumes](../how-it-works/StateInformation.md) of the user, who is the only one who can see them. It is `$XDG_DATA_HOME/ocre` if this variable is set. It is created when it is needed |
| `/var/lib/ocre` | With `ocre-daemon`: the same, for the daemon. Only the user `ocre` and root can see it |
| `/etc/ocre/registries` | [Mirrors, certificates and http](Images.md#certificates-mirrors-and-http) of registries. The packages do not create it |
| `/etc/ocre/trust` | The [trusted keys](Images.md#only-run-signed-images) for signed images. The packages do not create it |
| `/run/ocre/ocre.sock` | With `ocre-daemon`: control socket, for the group `ocre` |

With `sudo`, some configurations keep the environment of the user who types the command, for example with `sudo -E`. `ocre` notices if the directory belongs to somebody else, and then uses the home directory of root. So it never leaves files of root in your home directory.

A user without a home directory has to [choose a directory](modes/daemonless.md#working-directory).

## Update

An update is like a restart of the system for the containers that belong to a service: they are stopped, and the ones with the restart policies `always` and `unless-stopped` start again with the new version. Start the others with `ocre start`.

The other containers of `ocre-daemonless` are not touched. They continue with the old version until they are stopped, and it is possible that the new `ocre` command cannot control them. To stop them before the update, use `ocre shutdown`. After it, `ocre boot` starts them again.

## Change to the other package

Install it, and the first one is removed. In Fedora, add the option `--allowerasing`.

The two packages do not share anything. The images, the containers and the volumes of the first one stay where they are, but the second one does not use them, so create the containers again. If you go back to the first package, everything is still there. Enable its service again.

## Remove

```sh
sudo apt remove ocre-daemonless
```

or, in Fedora:

```sh
sudo dnf remove ocre-daemonless
```

This stops the containers that belong to a service. With `ocre-daemonless`, run `ocre shutdown` before this if you have others.

The files are never removed, also not with `apt purge`, because the volumes can have your data. If you do not need them anymore, remove `~/.local/share/ocre` or `/var/lib/ocre`. The user and the group `ocre` also stay, so nobody else can get their files by accident.

## Build the packages

This needs Docker, and the submodules of the repository:

```sh
git submodule update --init --recursive
packages/build.sh deb
packages/build.sh rpm
```

The packages are in `build/packages`, each one with its [SBOM](../contributing/Sbom.md), which lists what is in it. They are for the processor of your computer. For another one, add for example `linux/arm64`.

The script first makes the manual pages from the documentation, in `build/man`. [Render the documentation](../contributing/RenderDocs.md#manual-pages) explains how.

The build is in the oldest distribution that is supported, so the packages also work in the newer ones. To test them, check [Package tests](../contributing/tests/PackageTests.md).

### Without a package

It is also possible to install the programs from a build:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DOCRE_SYSTEM_PATHS=ON
cmake --build build
sudo cmake --install build --component daemon
sudo systemd-sysusers
sudo systemctl enable --now ocred.service
```

`systemd-sysusers` creates the user and the group `ocre`. Then [add yourself to the group](#with-the-daemon). The component `daemonless` does not need this, and has the service [`ocre@.service`](#start-with-the-system).

This does not install the manual pages, because the build of Ocre does not need the tools that make them. To have them, [make them first](../contributing/RenderDocs.md#manual-pages), and add `-DOCRE_MAN_DIR=$PWD/build/man` to the first command.

The components are `daemon` and `daemonless`. `make install` does not include any of them, because it is for the Ocre Library: it installs the headers and the static libraries. An application then includes `<ocre/ocre.h>`, and links with `-lOcreCore -lOcreRuntimeWamr -lOcreVfs -lOcrePlatform -lOcreCommon -liwasm -lm -ldl -lpthread`. [Linux application](../building/application/CustomLinuxApplication.md) shows the other way, which builds the library together with the application.
