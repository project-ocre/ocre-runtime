<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocred

The Ocre daemon for Linux, in the package `ocre-server`. This page is also its manual: `man ocred`.

NuttX has another program with this name, for the [monolithic mode](../modes/monolithic.md#ocred). <!-- only: website -->

## Synopsis

```
ocred [-v] [-w WORKDIR] [-H ADDRESS]... [-K KEY_FILE] [--allow-tcp-without-key] [--only-signed-images] [-G GROUP] [-P PID_FILE] [-l LOG_FILE]
```

## Description

`ocred` runs containers from OCI images, whose programs are WebAssembly. Use [`ocre`](ocre.md) to control them.

Normally, it is the service `ocred.service`, which runs as the user `ocre`. So the containers also run as this user.

| What happens | The containers |
|--------------|----------------|
| `ocred` starts | It starts the ones with the restart policy `always`, and the ones with `unless-stopped` that the user has not stopped, if they were started before |
| `ocred` is stopped | It stops all of them |
| `ocred` crashes | They keep running, and the next daemon controls them |

Whoever can connect to the control socket has the permissions of the daemon. So only its own user, root, and the members of the group of `-G` can do it. In the service, this is the group `ocre`.

## Options

| Option | What it does |
|--------|--------------|
| `-v` | Also shows each request and its answer, with the reason if it failed |
| `-w WORKDIR` | The working directory, with the images, the containers and the volumes |
| `-H ADDRESS` | Where it listens: `unix://PATH`, only the path, or `tcp://HOST:PORT`. It can be given up to 8 times. Without it, there is only the default socket. With it, there are only the ones that you give |
| `-K KEY_FILE` | The keys of the clients for `tcp://`. [Remote control](../RemoteControl.md#with-a-key) explains the file |
| `--allow-tcp-without-key` | Is needed for `tcp://` without `-K`. **Everybody who can reach the address gets the permissions of the daemon.** |
| `--only-signed-images` | Only accepts images that a [trusted key](../SignedImages.md#trust-a-key) has signed. Without a valid key, it refuses all of them |
| `-G GROUP` | The members of this group can also use the local sockets. By default, only the user that runs the daemon and root can |
| `-P PID_FILE` | Writes the process ID of the daemon to this file, and removes it at the end. By default, there is none. This is for systems without systemd |
| `-l LOG_FILE` | Appends the messages to this file, and not to the standard error. If the daemon does not start, the reason is still in the standard error. To rotate the file, rename it and send a `SIGHUP`: then the daemon creates a new one. The commands that are running at this moment, such as `ocre run` without `-d`, still use the old file until they end. So do not compress or delete it at once. The output of the containers is not in it, but in [`ocre logs`](ocre.md#ocre-container-logs) |
| `-h` | Shows the options |

## Signals

| Signal | What it does |
|--------|--------------|
| `SIGTERM`, `SIGINT` | Stops all the containers, and then the daemon. A container that does not end by itself is killed after 10 seconds. A second signal ends the daemon at once, and the containers still end in this time |
| `SIGHUP` | With `-l`, opens the log file again. Without it, ends the daemon at once, as after a crash: the containers keep running |

## Environment

The daemon downloads the images for `ocre pull`, `ocre load URL`, `ocre run` and `ocre create`. So these are the variables of the daemon, and not the ones of whoever types the command. For the service, set them with `sudo systemctl edit ocred.service`.

| Variable | What it is |
|----------|------------|
| `http_proxy`, `https_proxy`, `no_proxy` | The proxy for the downloads |
| `SSL_CERT_FILE` | A file with the certificates that are trusted for https, instead of the ones of the system |

## Files

These are the defaults of the package:

| Path | What it is |
|------|------------|
| `/var/lib/ocre` | The working directory. Only the user `ocre` and root can see it |
| `/run/ocre/ocre.sock` | The control socket |
| `/etc/ocre/registries` | [Mirrors, certificates and http](../Images.md#certificates-mirrors-and-http) of registries. It does not have to exist |
| `/etc/ocre/trust` | The [trusted keys](../SignedImages.md#trust-a-key) for signed images. It does not have to exist |

In a [build from the source](../modes/daemon.md#build-it-from-the-source), they are `./src/ocre/var/lib/ocre` and `/tmp/ocre.sock`, and `./src/ocre/etc/ocre` takes the place of `/etc/ocre`.

## See also

- [`ocre`](ocre.md), the command line
- [Install on Linux](../Packages.md#security-of-the-daemon), for the security of the daemon, the ports and the devices
- [Daemon](../modes/daemon.md), for how it works
- `systemctl(1)` and `journalctl(1)`, for the service and its messages
