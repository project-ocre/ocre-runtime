<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocre without a daemon

The `ocre` command of the package `ocre-daemonless`. It runs the containers by itself. On Linux, this page is also the manual: `man ocre`.

## Synopsis

```
ocre [-w WORKDIR] [-v] COMMAND [ARG...]
```

## Description

`ocre` runs WebAssembly containers. There is no daemon: each container has its own processes, and everything else is in the working directory.

Each user has a different working directory, also root. So `sudo ocre` shows the containers of root, and not the ones of who types it. Do not use `sudo` for your own containers.

The containers run as the user who starts them. So the directories and files of `-v` are the ones that this user can read.

## Options

These come before the command:

- `ocre -w WORKDIR`: The working directory, with the images, the containers and the volumes. It must be the first option. Without it, the environment variable `OCRE_WORKDIR` is used, and then the default.
- `ocre -v`: Shows the messages of Ocre and of the runtime engine, until the container starts.

## Commands

The commands are the same in all the programs. [Ocre CLI](commands.md) describes all of them, with their options.

## Commands of the service

Only this program has these two commands. They are for the system, and not for the user:

- `ocre boot` starts the containers that should be running, according to their [`--restart` policy](commands.md#start-at-boot). The service uses it when the system starts.
- `ocre shutdown` stops all the containers. The ones with a restart policy start again with the next `ocre boot`. The service uses it when the system stops.

The service is `ocre@USER.service`. It starts the containers of one user when the system starts, before anybody logs in. The administrator enables it for each user that needs it:

```sh
sudo systemctl enable --now ocre@alice.service
```

## Environment

| Variable | What it is |
|----------|------------|
| `OCRE_WORKDIR` | The working directory, if there is no `-w`. `sudo` normally removes it |
| `XDG_DATA_HOME` | If it is set, the default working directory is `$XDG_DATA_HOME/ocre` |
| `http_proxy`, `https_proxy`, `no_proxy` | The proxy for `ocre pull` |
| `SSL_CERT_FILE` | A file with the certificates that `ocre pull` trusts for https, instead of the ones of the system |

## Files

| Path | What it is |
|------|------------|
| `~/.local/share/ocre` | The default working directory. It is created if it does not exist. Only this user can read it |

In a [build from the source](../programs/daemonless.md#working-directory), the default working directory is `./src/ocre/var/lib/ocre`.

## See also

- [Virtual files](../vfs/README.md), for the option `-D`
- [Install Ocre on Linux](../Packages.md), for the service
- [Daemonless](../programs/daemonless.md), for how it works
