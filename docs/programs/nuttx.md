<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon for NuttX

On NuttX, Ocre has a daemon, as on Linux: `ocred` runs the containers, and the `ocre` command controls it. [Daemon](daemon.md) explains both, and this page only has what is different on NuttX. [Get started with NuttX](../GetStartedNuttx.md) explains how to build them.

## Differences to the daemon for Linux

The [`ocre` commands](../cli/commands.md) and the [protocol](../DaemonProtocol.md) between `ocre` and `ocred` are the same. If a command cannot do something on NuttX, it fails with a message.

The main difference is where a container runs. On Linux, each container is a process. On NuttX, it is a thread of `ocred`, because our builds have no processes with their own memory: all the programs share the memory of the device. The threads and the files of a program end with it, so the containers have to belong to a program that does not end.

| | Linux | NuttX |
|---|-------|-------|
| A container | A process, with another one that supervises it | A thread of `ocred` |
| What `ocred` does for a command | In a process | In a thread. There can be `CONFIG_OCRE_MAX_COMMANDS` at the same time, including the ones that wait for a container. The next command fails with "Too many commands are running" |
| A container has an error | Only this container ends | The same |
| The runtime engine has an error | Only the container that it runs ends | The whole device crashes |
| `ocred` crashes | The containers keep running, and the next daemon controls them | The whole device crashes |
| `ocred` is stopped | It stops all the containers | The same |
| After a restart | The containers are there, with their logs and exit codes | The [containers are there](#after-a-restart), but their logs and exit codes are lost |
| When the containers start again | Before `ocred` serves the first command | 5 seconds after `ocred`, by default |
| The logs | In files | In RAM. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of each one |
| Who can control `ocred` | Root, the user that runs it, and the members of a group that you choose | Every program of the device |
| Options | [Several](daemon.md#daemon-options) | Only the [working directory](#ocred). The others are [options of the build](../GetStartedNuttx.md#options) |
| How `ocred` starts | As a service of systemd, or with `&` | Our [firmware](../samples/firmware.md#nuttx) starts it. In your own system, with `&` or in a startup script |
| More than one daemon | Yes. `ocre -H` selects one | No |
| Ctrl-C in `ocre pull` | Cancels the download | You get the shell back, but `ocred` finishes the download |
| `ocre pull` with https | Yes | If it is [enabled in the build](../GetStartedNuttx.md#downloads-with-https) |
| The connection to the terminal is lost | Every command ends, as after Ctrl-C | Only [some commands](#ssh) notice it |
| After Ctrl-D in `ocre attach` | The container can read again | The container cannot read again until its next start |

## ocred

Our firmware starts it. In your own system, start it once, before the first `ocre` command:

```text
nsh> ocred &
```

| Option | What it does |
|--------|--------------|
| `-w WORKDIR` | The [working directory](../StateInformation.md). The default is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` |
| `-h` | Shows the options |

It writes its messages, such as the problems of the system, to the terminal where it was started. If a command fails, `ocre` itself says why. To stop it, use `pkill -15 ocred`. If somebody is downloading an image, it waits until this is finished. Do not use another signal, because then NuttX does not get back the memory of the containers.

## After a restart

When `ocred` starts, the containers are still there, except for the ones that were created with `--rm`. It does not matter if only `ocred` was stopped, or if the device was reset or lost its power. The ones that should [start at boot](../cli/commands.md#start-at-boot) start again. All the others are shown as `CREATED`, and you can start them. The logs and the exit codes are lost.

They start 5 seconds after `ocred`. If a container resets the device each time that it runs, you have this time to remove it with `ocre rm`. Change the time with `CONFIG_OCRE_START_DELAY`. With 0, they start immediately. With `CONFIG_OCRE_KEEP_CONTAINERS=n`, there are no containers after a restart.

This needs a working directory in the flash, and not in RAM. **We test it with littlefs, and recommend it.** Its files are complete also if the power is lost at any moment. Other file systems of NuttX can work, but FAT, for example, can be damaged by a loss of power.

The flash is only written when you create, remove, start or stop a container, and never when a container exits or starts again by itself. [What is written to the flash](../CustomZephyrApplication.md#what-is-written-to-the-flash) has the details, which are the same as on Zephyr.

If a container cannot be used anymore, for example because the new firmware does not have an option that it needs, it is shown as `ERROR`, and `ocred` writes the reason to its terminal. You can only remove it, or go back to the old firmware.

**The settings of the containers are not encrypted.** This includes the environment variables. Who has the device can read them, so be careful with passwords and keys.

## Files and pipes

Pipes need `CONFIG_NSH_PIPELINE=y`. The version of NuttX that we test has these bugs in its shell. Our builds correct them, with [patches](../GetStartedNuttx.md#add-it-to-your-own-system). Without the patches:

- `2> FILE` and `2>&1` have no effect for programs that are a part of the firmware, such as `ocre`.
- In `a | b`, `a` is not told when `b` ends. For example, `yes | head -n 1` leaves `yes` there forever.
- In `a < FILE | b`, `b` also reads `FILE`, and not the output of `a`. It is the same with `>` and `2>`.

## Ctrl-C

[Ctrl-C](daemon.md#ctrl-c) needs some [options](../GetStartedNuttx.md#options) of NuttX. Our firmware has them.

## SSH

Our firmware has an SSH server, so you can use its shell over the network, and have more than one. There is no user in the firmware, so nobody can log in at first. In the console, create one, connect the board to the network, and start the server:

```text
nsh> useradd USER PASSWORD
nsh> dropbear &
```

Then log in from your computer, with the address of the board:

```sh
ssh -p 2222 USER@192.168.1.10
```

The key of the server and the users are in the flash, so you only have to start the server again after a restart. It creates its key when it starts for the first time. **On the ESP32-S3, connect the Wi-Fi before that,** because the chip only has good random numbers while its radio is on.

The server only accepts passwords, and not the keys of users. Every user can do everything, as in the console.

Ctrl-C works as in the console. But if the connection is lost, or if you close it, NuttX does not tell the programs of the session:

| Command | After the connection is lost |
|---|---|
| `ocre attach` | It ends, and the container continues |
| `ocre run` and `ocre start` | A container that reads its input gets the end of it. Another one continues |
| `ocre logs -f` and `ocre wait` | They continue until the container ends |
| `ocre stop` and `ocre pull` | They finish |

A command that continues still counts for `CONFIG_OCRE_MAX_COMMANDS`. To end one, use another session:

- `ocre kill` ends the container, and all the commands that wait for it.
- `pkill -15 ocre` ends all the `ocre` commands, as Ctrl-C does. So it also kills the containers of `ocre run`, but not the detached ones.

To leave the server out, put the line `# CONFIG_NETUTILS_DROPBEAR is not set` in a file, and use it with the option `-c` of the [build script](../samples/firmware.md#nuttx). It needs about 180 KB of the flash.

## Client library

The [client library](daemon.md#client-library) is for other applications of the device. All the programs of NuttX are linked together, and `ocred` already has the functions of `ocre/ocre.h`. So the ones of the client begin with `ocre_client_`. You do not have to write this: add this line to the `Makefile` of your application, and `ocre_container_start()` is the one of the client.

```make
CFLAGS += -include $(APPDIR)/system/ocre/generated/client_names.h
```

Without it, the application uses the Ocre Library itself, and then `ocred` cannot run at the same time.

If nobody needs the `ocre` command, leave it out with `CONFIG_SYSTEM_OCRE_CLI=n`. The client library is only in the firmware if a program uses it.
