<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocre with the daemon

The `ocre` command of the package `ocre-daemon`. It controls the containers of the [`ocred`](ocred.md) daemon. On Linux, this page is also the manual: `man ocre`.

## Synopsis

```
ocre [-H SOCKET_PATH] [-v] COMMAND [ARG...]
```

## Description

`ocre` runs WebAssembly containers. It sends each command to the `ocred` daemon, which does the work. So the daemon must be running.

For the daemon that is a service of the system, only root and the members of the group `ocre` can use it. To join the group, run this command, and log in again:

```sh
sudo usermod -aG ocre "$USER"
```

The containers run as the user `ocre`, and not as the one who types the command. So the directories and files of `-v` are the ones that this user can read. [Mount a directory](../Packages.md#mount-a-directory) has the solutions.

Do not use `sudo` for the commands.

## Options

These come before the command:

- `ocre -H SOCKET_PATH`: The control socket of the daemon. It must be the first option. The default is `/run/ocre/ocre.sock`.
- `ocre -v`: Shows the requests to the daemon, and its responses.

## Commands

The commands are the same in all the programs. [Ocre CLI](commands.md) describes all of them, with their options.

## Environment

| Variable | What it is |
|----------|------------|
| `OCRE_SOCKET` | The control socket of the daemon, if there is no `-H` |

The daemon downloads the images. So the variables for the proxy and for the certificates are the ones of [`ocred`](ocred.md#environment), and not the ones of this command.

## Files

| Path | What it is |
|------|------------|
| `/run/ocre/ocre.sock` | The default control socket |

In a [build from the source](../programs/daemon.md), the default control socket is `/tmp/ocre.sock`.

## See also

- [`ocred`](ocred.md), the daemon
- [Virtual files](../vfs/README.md), for the option `-D`
- [Install Ocre on Linux](../Packages.md), for the service, the group and the security of the daemon
- [Daemon](../programs/daemon.md), for how it works
