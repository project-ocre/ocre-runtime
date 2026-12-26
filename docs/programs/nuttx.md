<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon for NuttX

This page is for who uses Ocre on a device with NuttX. On NuttX, `ocred` runs the containers, and `ocre` is the [command line](../cli/commands.md). [Get started with NuttX](../GetStartedNuttx.md) explains how to build them. They have the same names as the ones for [Linux](daemon.md), but they are other programs: on NuttX there are no processes, so everything is in the memory of `ocred`, as in the [firmware](../samples/firmware.md) for Zephyr.

## ocred

Start it once, before the first `ocre` command:

```text
nsh> ocred &
```

| Option | What it does |
|--------|--------------|
| `-w WORKDIR` | The [working directory](../StateInformation.md). The default is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` |
| `-h` | Shows the options |

It writes its messages, such as why a container could not be created, to the terminal where it was started.

To stop it, send `SIGTERM`, for example with `pkill -15 ocred`. It asks all the containers to end, in the same way as [`ocre stop`](../cli/commands.md#container-stop), and kills the ones that still run after 10 seconds. If somebody is downloading an image, it waits until this is finished. This is not the same as `ocre stop` for each container: the next time, the containers with a restart policy start again.

## After a restart

When `ocred` starts, the containers are still there, except for the ones that were created with `--rm`. It does not matter if only `ocred` was stopped, or if the device was reset or lost its power. The ones with the [restart policy](../cli/commands.md#start-at-boot) `always` start again, and the ones with `unless-stopped` too, unless you have stopped them. All the others are shown as `CREATED`, and you can start them. The logs and the exit codes are lost.

They start 5 seconds after `ocred`. If a container resets the device each time that it runs, you have this time to remove it with `ocre rm`. Change the time with `CONFIG_OCRE_START_DELAY`. With 0, they start immediately. With `CONFIG_OCRE_KEEP_CONTAINERS=n`, there are no containers after a restart.

This needs a working directory in the flash, and not in RAM. **We test it with littlefs, and recommend it.** Its files are complete also if the power is lost at any moment. Other file systems of NuttX can work, but FAT, for example, can be damaged by a loss of power.

The flash is only written when you create, remove, start or stop a container, and never when a container exits or starts again by itself. [What is written to the flash](../CustomZephyrApplication.md#what-is-written-to-the-flash) has the details, which are the same as on Zephyr.

If a container cannot be used anymore, for example because the new firmware does not have an option that it needs, it is shown as `ERROR`, and `ocred` writes the reason to its terminal. You can only remove it, or go back to the old firmware.

**The settings of the containers are not encrypted.** This includes the environment variables. Who has the device can read them, so be careful with passwords and keys.

## What is different from Linux

- The containers end together with `ocred`, also if it crashes. [After a restart](#after-a-restart), they are there again, but without their logs and exit codes.
- The containers are threads of `ocred`. If a container has an error, it only ends this one. But an error in the runtime engine crashes the whole device.
- The logs are in RAM.
- `ocre pull` only supports `https` if it is [enabled in the build](../GetStartedNuttx.md#downloads-with-https).
- `ocre` has no options to select another daemon, because there is only one.
- `ocre attach` cannot send the end of the input. So Ctrl-D is a key like any other, and at the end of a file or a pipe, the container still waits for more.

If a command is not supported, it fails with a message.

## Files and pipes

The input and the output of a command can be files or other programs, as on Linux. A container that is not detached reads the input of the command that starts it, and if nobody reads its output anymore, writing fails:

```text
nsh> ocre run cat.wasm < input.txt > output.txt
nsh> cat input.txt | ocre run cat.wasm | ocre run count.wasm
```

Pipes need `CONFIG_NSH_PIPELINE=y`. The version of NuttX that we test has these bugs in its shell. Our builds correct them, with [patches](../GetStartedNuttx.md#add-it-to-your-own-system). Without the patches:

- `2> FILE` and `2>&1` have no effect for programs that are a part of the firmware, such as `ocre`.
- In `a | b`, `a` is not told when `b` ends. For example, `yes | head -n 1` leaves `yes` there forever.
- In `a < FILE | b`, `b` also reads `FILE`, and not the output of `a`. It is the same with `>` and `2>`.

## Ctrl-C

It needs `CONFIG_TTY_SIGINT=y`. As on Linux, what it does depends on the command:

| Command | Ctrl-C |
|---------|--------|
| `ocre run` and `ocre start` of a container that is not detached | Kills the container |
| `ocre attach` | Kills the container |
| `ocre attach` with an input that is not a terminal, and `ocre logs -f` | Only stop showing the output |
| Any other | You get the shell back, but `ocred` finishes what it was doing. For example, `ocre stop` still stops the container, and `ocre pull` still downloads the image |

In a telnet session, NuttX only looks for Ctrl-C when a program reads from the terminal. So there it works for `ocre attach`, `ocre logs -f`, and a container that is reading its input, but not for the others. Use `ocre kill` in another session instead.

If the terminal is gone, for example because telnet lost its connection, it is the same, except that `ocre attach` leaves the container running.

## How it works

The threads and file descriptors of NuttX belong to a program, and end with it. So the containers have to belong to a program that does not end, which is `ocred`.

`ocre` connects to a local socket, and sends its arguments, together with its standard streams. `ocred` runs the command in a new thread, with the [Ocre Shell](../Design.md#components), and writes the output directly to the streams that it got. At the end, it sends the exit status. `src/programs/nuttx/command.h` describes the messages. This is not the [protocol of the daemon for Linux](../DaemonProtocol.md), because both programs are always in the same firmware.

Each command that runs needs a thread. There can be `CONFIG_OCRE_MAX_COMMANDS` at the same time, including the ones that wait for a container. The next one fails with "Too many commands are running".
