<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocre in a firmware

On Zephyr and NuttX, `ocre` is a command of the shell of the system. The commands are the ones of [Ocre CLI](commands.md). This page is a summary of what is different from Linux.

| | Zephyr | NuttX |
|---|--------|-------|
| What it is | A command of the Zephyr shell, in the [firmware](../samples/firmware.md) sample. A thread of the firmware runs the containers | A program of the NuttX shell. It needs [`ocred`](../programs/nuttx.md), which runs the containers |
| How to start | Nothing to do | `ocred &`, once |
| A container is | A thread of the firmware | A thread of `ocred` |

## Synopsis

```
ocre [-v] COMMAND [ARG...]
```

There is only one set of containers. So there are no options to choose a daemon or a working directory, and no `ocre boot` and `ocre shutdown`.

## What is different

| What | In a firmware |
|------|---------------|
| [`ocre logs`](commands.md#container-logs) | The logs are in RAM: 4 KB for each container by default. They are lost when the device restarts |
| [After a restart](commands.md#start-at-boot) | The containers are still there. The ones that do not start again are shown as `CREATED`, without their exit code |
| `ocre pull` | `https` only if it is enabled in the build. There is no proxy. Check [downloads](#downloads) |
| [`ocre attach`](commands.md#container-attach) | A line has at most 127 characters, and after Ctrl-D the container cannot read more |
| `ocre -v` | It shows nothing more. The messages are in the log of Zephyr, or in the terminal of `ocred`. |
| Users | There are none, so nothing checks who can read the source of `-v` |
| [AOT images](../WritingContainers.md#aot-images) | A container that only calculates cannot always be stopped, killed or paused |
| [Virtual files](../vfs/README.md) | There are also drivers for the pins and the registers of the board |

Only on Zephyr:

- The command works in all the shells at the same time, such as the console, telnet and MCUmgr. At most 4 commands can run at the same time. With more, they fail and say that `ocred` is busy. To change this, set `CONFIG_OCRE_MAX_COMMANDS`. With MCUmgr there is no keyboard, so `ocre attach` is not possible, and `ocre logs -f` cannot be stopped.
- Ctrl-C works as on Linux for the commands that wait for a container. Such a command also reads all the other keys, so what you type after its first second is lost.
- The output and the errors of a container both go to the shell. Pipes and files as input and output are not possible.

Only on NuttX:

- The input and the output of a command can be [files and pipes](../programs/daemon.md#input-and-output-of-the-containers), as on Linux.
- What [Ctrl-C](../programs/daemon.md#ctrl-c) does depends on the command.

## Downloads

`ocre pull` works as [on Linux](commands.md#image-pull), with these differences:

| | Zephyr | NuttX |
|---|--------|-------|
| https | If it is [enabled in the build](../ZephyrConfiguration.md#downloads-with-https) | If it is [enabled in the build](../GetStartedNuttx.md#downloads-with-https) |
| Trusted certificates | The ones that were chosen in the build | The same |
| Expired certificates | [Accepted by default](../ZephyrConfiguration.md#expired-certificates), because most devices do not know the date | [Accepted in our firmware](../GetStartedNuttx.md#downloads-with-https), for the same reason |
| A server with https that does not tell the length of the image | Refused | Refused, except if the server ends the encryption before it closes the connection |
| Length of the URL of a redirection | 2048 characters | 2500 characters in our firmware. For your own, [choose it](../Platform.md#nuttx) |
| Proxy | Not supported | Not supported |
| Time to connect to the server | `CONFIG_NET_SOCKETS_CONNECT_TIMEOUT` of Zephyr, 3 seconds by default, and `CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT` for https | 60 seconds with http, as on Linux. With https, the network of NuttX decides |
| Two downloads at the same time | The second one fails | The same |
| Progress, and Ctrl-C | No progress. A download cannot be interrupted | No progress. Ctrl-C gives the shell back, and the download goes on |

There is one more difference for a URL with http that redirects to https: if this server then redirects back to http, Linux follows it, and the firmware refuses it.

## See also

- [Firmware sample](../samples/firmware.md): how to build it, and how to use the command in it
- [`ocred` on NuttX](../programs/nuttx.md)
- [Configuration for Zephyr](../ZephyrConfiguration.md) and [options for NuttX](../GetStartedNuttx.md#options)
