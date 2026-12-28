<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Monolithic

In this mode, everything is in one program: the containers, the [`ocre`](../cli/ocre.md) command, and usually the operating system. This is how Ocre works in the shell of NuttX and of Zephyr. This page is for both. [Monolithic for NuttX](nuttx.md) and [Monolithic for Zephyr](zephyr.md) have what is only there.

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
| The [logs](../cli/ocre.md#container-logs) | In files | In RAM. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of each one, 4 KB by default |
| Who can control the containers | Root, the user that runs the daemon, and the members of a group that you choose | Everybody who can use a shell, and every program of the device. There are no users, so nothing checks who can read the source of `-v` |
| Options to choose a daemon or a working directory | [Several](../cli/ocred.md#options) | The `ocre` command has none, because there is only one set of containers. Most of the settings are options of the build |
| `ocre -v` | Shows the requests and the answers | Shows nothing more. The messages are where `ocred` was started, or in the log of Zephyr |
| `ocre pull` with https | Yes | If it is enabled in the build. There are [more differences](../cli/ocre.md#differences-between-the-systems) |
| After Ctrl-D in `ocre attach` | The container can read again | The container [cannot read more](../cli/ocre.md#container-attach) until its next start |
| [AOT images](../../containers/WritingContainers.md#aot-images) | They can always be stopped, killed and paused | Not always, while such a container only calculates |
| [Virtual files](../vfs/README.md) | | There are also drivers for the pins and the registers of the board |

NuttX and Zephyr are also different from each other:

| | [NuttX](nuttx.md) | [Zephyr](zephyr.md) |
|---|---|---|
| The server | The program `ocred`, which can be stopped and started again | A thread of the firmware, which is always there |
| The `ocre` command | A program | A command of the shell. It runs in the thread of the shell |
| The input and output of a command | [Files and pipes](nuttx.md#files-and-pipes) are possible | Only the shell |
| The input of a container that is not detached | The one of the command | It has none |
| The shell over the network | [SSH](nuttx.md#ssh) | [telnet](../../building/samples/firmware.md#shells-of-zephyr), which has no encryption |
| Another program can control the containers | Yes, with the [client library](../../building/application/ClientLibrary.md) | Your application has the context itself, and calls the functions of the [Ocre Library](../../building/application/OcreLibrary.md) |

## Priority

NuttX and Zephyr always run the thread with the highest priority that does not wait. A container could so block everything else. This is why its program runs with a lower priority:

- **On NuttX,** it is one less than the one of `ocred`. [Threads](../../building/application/NuttxConfiguration.md#threads) has the numbers.
- **On Zephyr,** it is the lowest one of an application, `K_LOWEST_APPLICATION_THREAD_PRIO`. The shell has the same one, and both share the processor. [Threads](../../building/application/ZephyrConfiguration.md#threads) has more about it.

The containers have the same priority as each other. This is also true for the threads that they create.

## See also

- [Firmware sample](../../building/samples/firmware.md): how to build it, and how to use the command in it
- Configuration for [NuttX](../../building/application/NuttxConfiguration.md) and for [Zephyr](../../building/application/ZephyrConfiguration.md): the options, the memory and the limits
