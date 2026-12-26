<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon for NuttX

On NuttX, `ocred` runs the containers, and `ocre` is the [command line](../OcreCli.md). [Get started with NuttX](../GetStartedNuttx.md) explains how to build them. They have the same names as the ones for [Linux](daemon.md), but they are other programs: on NuttX there are no processes, so everything is in the memory of `ocred`, as in the [firmware](../samples/firmware.md) for Zephyr.

## ocred

Start it once, before the first `ocre` command:

```
nsh> ocred &
```

| Option | What it does |
|--------|--------------|
| `-w WORKDIR` | The [working directory](../StateInformation.md). The default is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` |
| `-h` | Shows the options |

It writes its messages, such as why a container could not be created, to the terminal where it was started.

To stop it, send `SIGTERM`, for example with `pkill -15 ocred`. It asks all the containers to end, in the same way as [`ocre stop`](../OcreCli.md#container-stop), and kills the ones that still run after 10 seconds. The ones that wait to start again because of their restart policy do not start anymore. If somebody is downloading an image, it waits until this is finished.

## What is different from Linux

- **The containers are lost when `ocred` ends**, also when the device restarts. The images and the volumes stay in the working directory, if it is not in RAM.
- Nothing starts at boot, also not with `--restart always`. While `ocred` runs, the [restart policies](../OcreCli.md#container-create) are the same.
- The containers are threads of `ocred`. If a container has an error, it only ends this one. But an error in the runtime engine crashes the whole device.
- The logs are in RAM.
- `ocre pull` only supports `https` if it is [enabled in the build](../GetStartedNuttx.md#downloads-with-https).
- `ocre` has no options to select another daemon, because there is only one.
- `ocre attach` cannot send the end of the input. So Ctrl-D is a key like any other, and at the end of a file or a pipe, the container still waits for more.

If a command is not supported, it fails with a message.

## Files and pipes

The input and the output of a command can be files or other programs, as on Linux. A container that is not detached reads the input of the command that starts it, and if nobody reads its output anymore, writing fails:

```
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
