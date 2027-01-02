<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Monolithic

In this mode, everything is in one program: the containers, the [`ocre`](../cli/ocre.md) command, and usually the operating system. This is how Ocre works in the shell of NuttX and of Zephyr. Most of this page is for both. What is only on one of them is in [On NuttX](#on-nuttx) and [On Zephyr](#on-zephyr).

## When to use it

On a device with NuttX or Zephyr, always, if you want to use the `ocre` command. There are no processes with their own memory there, so the [daemon](daemon.md) and [daemonless](daemonless.md) modes, which start a process for each container, are not possible.

To get it, use our [firmware](../../building/samples/firmware.md), or add it to your own system, with [NuttX](../../building/application/CustomNuttxApplication.md) or with [Zephyr](../../building/application/CustomZephyrApplication.md). An application that needs no shell can use the [library](library.md) alone.

## How it works

There are two parts, as in the daemon mode:

- **The server** has all the containers, and each one is a thread of it. On NuttX, this is the program `ocred`. On Zephyr, it is a thread of the firmware.
- **The `ocre` command** sends a request to the server, with the [control protocol](../../how-it-works/ControlProtocol.md), and shows the answer.

So a command that waits, such as `ocre wait`, does not block the other shells, and a container that was started in one shell can be stopped in another one.

The containers have a lower [priority](#priority) than what controls them. So `ocre kill` also works while a container calculates all the time.

The images, the containers and the volumes are in the flash. They are still there [after a restart](../../building/samples/firmware.md#after-a-restart-of-the-device).

## Differences to the daemon

The commands are the same, and so is the code of the client. The main difference is that a container is not a process. If a command cannot do something here, it fails with a message.

| | [Daemon](daemon.md), on Linux | Monolithic, on NuttX and Zephyr |
|---|---|---|
| A container | A process, with another one that supervises it | A thread of the server |
| What the server does for a command | In a process | In a thread. There can be `CONFIG_OCRE_MAX_COMMANDS` at the same time, including the ones that wait for a container: 8 on NuttX and 4 on Zephyr, by default. The next command fails with "Too many commands are running" |
| A container calculates all the time | The other programs still run | The same, because of the [priority](#priority) |
| A container has an error | Only this container ends | The same |
| The runtime engine has an error | Only the container that it runs ends | The whole device crashes |
| The server crashes | The containers keep running, and the next daemon controls them | The whole device crashes |
| After a restart | The containers are there, with their logs and exit codes | The [containers are there](../cli/ocre.md#start-at-boot), but their logs and exit codes are lost. The ones that do not start again are `CREATED` |
| When the containers start again | Before the daemon serves the first command | 5 seconds after the server has started, by default. So there is time to remove a container that resets the device |
| The [logs](../cli/ocre.md#ocre-container-logs) | In files | In RAM. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of each one, 4 KB by default |
| Who can control the containers | Root, the user that runs the daemon, and the members of a group that you choose | Everybody who can use a shell, and every program of the device. There are no users, so nothing checks who can read the source of `-v` |
| Options to choose a daemon or a working directory | [Several](../cli/ocred.md#options) | The `ocre` command has none, because there is only one set of containers. Most of the settings are options of the build |
| `ocre -v` | Shows the requests and the answers | Shows nothing more. The messages are where `ocred` was started, or in the log of Zephyr |
| Downloads with https, which most registries need | Yes | If it is enabled in the build. There are [more differences](../cli/ocre.md#differences-between-the-systems) |
| After Ctrl-D in `ocre attach` | The container can read again | The container [cannot read more](../cli/ocre.md#ocre-container-attach) until its next start |
| [AOT images](../../containers/WritingContainers.md#aot-images) | They can always be stopped, killed and paused | Not always, while such a container only calculates |

NuttX and Zephyr are also different from each other:

| | [NuttX](#on-nuttx) | [Zephyr](#on-zephyr) |
|---|---|---|
| The server | The program `ocred`, which can be stopped and started again | A thread of the firmware, which is always there |
| The `ocre` command | A program | A command of the shell. It runs in the thread of the shell |
| The input and output of a command | [Files and pipes](#files-and-pipes) are possible | Only the shell |
| The input of a container that is not detached | The one of the command | What you type in the shell |
| The shell over the network | [SSH](../RemoteShell.md#nuttx) | [SSH](../RemoteShell.md#zephyr) |
| Another computer can control the containers | With the [remote control](../RemoteControl.md#nuttx-and-zephyr), once you have created a key | The same |
| Another program can control the containers | Yes, with the [client library](../../building/application/ClientLibrary.md) | Your application has the context itself, and calls the functions of the [Ocre Library](../../building/application/OcreLibrary.md) |

## Priority

NuttX and Zephyr always run the thread with the highest priority that does not wait. A container could so block everything else. This is why its program runs with a lower priority:

- **On NuttX,** it is one less than the one of `ocred`. [Threads](../../building/application/NuttxConfiguration.md#threads) has the numbers.
- **On Zephyr,** it is the lowest one of an application, `K_LOWEST_APPLICATION_THREAD_PRIO`. By default, the shell of Zephyr has the same one, and then a busy container can stop it for a long time. So our firmware gives the shell a higher priority. Do the same in your own application: [Threads](../../building/application/ZephyrConfiguration.md#threads) has the options.

The containers have the same priority as each other. This is also true for the threads that they create.

## On NuttX

The program `ocred` has all the containers, and the `ocre` command controls it. The threads and the files of a program of NuttX end with it. So the containers have to belong to a program that does not end, and this is `ocred`. It is not the [daemon for Linux](daemon.md), which has the same name: that one starts a process for each container.

### ocred

Our firmware starts it. In your own system, start it once, before the first `ocre` command:

```text
nsh> ocred &
```

| Option | What it does |
|--------|--------------|
| `-w WORKDIR` | The [working directory](../../how-it-works/StateInformation.md). The default is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` |
| `-h` | Shows the options |

It writes its messages, such as the problems of the system, to the terminal where it was started. If a command fails, `ocre` itself says why. To stop it, use `pkill -15 ocred`, or Ctrl-C if you started it without `&`. If somebody is downloading an image, it waits until this is finished. Do not use another signal, because then NuttX does not get back the memory of the containers.

### After a restart

If only `ocred` was stopped, it is the same as [after a restart of the device](../../building/samples/firmware.md#after-a-restart-of-the-device): when `ocred` starts again, the containers are still there, and the ones that should run start after 5 seconds.

This needs a working directory in the flash, and not in RAM. **We test it with littlefs, and recommend it.** Its files are complete also if the power is lost at any moment. Other file systems of NuttX can work, but FAT, for example, can be damaged by a loss of power.

If a container is shown as `ERROR`, `ocred` writes the reason to its terminal.

### Files and pipes

The input and the output of a command can be files and other programs, [as on Linux](daemon.md#input-and-output-of-the-containers):

```text
nsh> ocre run cat < input.txt > output.txt
nsh> cat input.txt | ocre run cat | ocre run count
```

Pipes need `CONFIG_NSH_PIPELINE=y`. The version of NuttX that we test has these bugs in its shell. Our builds correct them, with [patches](../../contributing/ChangesInNuttx.md). Without the patches:

- `2> FILE` and `2>&1` have no effect for programs that are a part of the firmware, such as `ocre`.
- In `a | b`, `a` is not told when `b` ends. For example, `yes | head -n 1` leaves `yes` there forever.
- In `a < FILE | b`, `b` also reads `FILE`, and not the output of `a`. It is the same with `>` and `2>`.

### Ctrl-C and Ctrl-D

Ctrl-C does the same [as on Linux](daemon.md#ctrl-c), in the serial console and with SSH, also if the command is a part of a pipeline. There are two differences:

- `ocred` finishes a download, although you get the shell back at once.
- With SSH, Ctrl-C does not arrive if there are more than about 1000 characters before it that the container has not read. On Linux, this only happens with more than 4095. Use `ocre kill` in another terminal.

A container gets what you type one line at a time, in the serial console and with SSH. A line can have at most 255 characters. Until you press Enter, Backspace deletes the last character, and Ctrl-U all of them. Ctrl-D at the start of a line ends the input of the container. In the middle of a line, the container gets what you have typed so far. So a container cannot wait for a single key, such as `q`: it only gets it after Enter. In your own system, this needs our [patches](../../contributing/ChangesInNuttx.md#the-patches) for NuttX.

Ctrl-C needs some [options](../../building/application/NuttxConfiguration.md#the-ocre-command) of NuttX, which our firmware has.

### Your own programs

Another application of the device can control the containers too, with the [client library](../../building/application/ClientLibrary.md#nuttx).

## On Zephyr

`ocre` is a command of the shell, and a thread of the firmware has all the containers. There is nothing to start. The command is there as soon as the shell is ready.

### Shells

The command works in all the shells at the same time, such as the console, [SSH](../RemoteShell.md#zephyr) and MCUmgr. Each command answers in the shell where it was typed. While a container that is not detached runs, its shell cannot be used for anything else.

At most 4 commands can run at the same time. To change this, set [`CONFIG_OCRE_MAX_COMMANDS`](../../building/application/ZephyrConfiguration.md#limits).

With MCUmgr, there is no keyboard. So `ocre attach` and `ocre logs -f` are not possible, and Ctrl-C cannot end a command. Use another shell, for example for `ocre kill`.

### Input and output

- The output and the errors of a container both go to the shell. Files and pipes as input and output are not possible.
- A container that is not detached gets what you type, one line at a time. A line can have at most 127 characters, and Backspace deletes the last one. After Ctrl-D at the start of a line, the container finds the end of its input, until it starts again. What you type after it is lost.
- You can also paste a long text, if the container reads it. In a serial console, nothing stops your computer if the device is too slow, and only 256 characters can wait there. So if something is missing, paste less at once, or use SSH.
- If the container does not read what you type, this is different from Linux:
  - In the first second of its program, it stays in the shell. If the container ends, it is the next command. So you can paste several commands at once.
  - After this, it is for the container. About 1000 characters are kept.
  - What you type after these waits in the shell for one more second, and is then lost. If the container ends in this second, the shell gets it as a command.
- With MCUmgr, a container that is not detached has no input, so it finds the end of it at once.

### Ctrl-C

It ends the commands that wait for a container, [as on Linux](daemon.md#ctrl-c). To notice it, such a command reads all the keys after its first second. So the other keys that you type are lost, and do not go to the next command. If the command runs a container that is not detached, the container gets them.

For such a container, Ctrl-C can need more time:

- While the container starts, it waits until the program runs.
- If the program does not read its input, this can take up to two seconds: one until Ctrl-C is noticed, and one until the program has ended, as with `ocre kill`.
- If there are more than about 1000 characters before it that the container has not read, it has to wait for them. On Linux, this only happens with more than 4095. If the container reads none of them for one second, they are lost, and Ctrl-C works. To end the container at once, use `ocre kill` in another shell.

A download, with `ocre pull`, `ocre load` or `ocre run`, cannot be interrupted.

## See also

- [Firmware sample](../../building/samples/firmware.md): how to build it, and how to use the command in it
- [Remote control](../RemoteControl.md): the `ocre` command of a computer, for the containers of the device
- [Shell over the network](../RemoteShell.md): SSH, for a second terminal, or without a cable
- Configuration for [NuttX](../../building/application/NuttxConfiguration.md) and for [Zephyr](../../building/application/ZephyrConfiguration.md): the options, the memory and the limits
