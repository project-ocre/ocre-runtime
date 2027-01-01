<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Library

In this mode, your own application runs the containers, with the [Ocre Library](../../building/application/OcreLibrary.md). There is no `ocre` command and no daemon. It works on Linux, NuttX and Zephyr.

## When to use it

- Your product is one application, and the containers are a part of it. For example, they are plugins that can be updated without a new firmware.
- Your application decides what runs, and not a user with a shell.
- There is no room for the `ocre` command, or no terminal to use it.

Another mode is better in these cases:

- You want to type commands, or use Ocre in scripts. Use the [daemon](daemon.md) or [daemonless](daemonless.md) on Linux, and the [monolithic](monolithic.md) mode on NuttX and Zephyr.
- The containers must continue to run when your application ends or crashes. Use the daemon on Linux, and `ocred` on NuttX. Your application can still control them, with the [client library](../../building/application/ClientLibrary.md). It has the same functions as the Ocre Library, but `ocred` runs the containers.
- You want both on Zephyr, your application and the `ocre` command. This is the [monolithic](monolithic.md) mode: an application that uses the Ocre Library, and also runs the server of the command. You can [do the same](../../building/application/CustomZephyrApplication.md#the-ocre-command) in yours.

## How it works

Your application calls the functions of the library, for example to create a container and to start it. Each container is a thread of your application, on all the systems.

| What | In this mode |
|------|--------------|
| Who starts and stops the containers | Your code. The library itself only starts a container again if it has a [restart policy](../../building/application/ContainerLifetime.md#containers-that-start-again-or-remove-themselves) |
| Start at boot | Your code asks for it, with [one function](../../building/application/ContainerLifetime.md#containers-after-a-restart) |
| When the application ends | All the containers end too |
| After a restart of the application or the device | The images are still there. The containers are gone, if you do not [keep them](../../building/application/ContainerLifetime.md#containers-after-a-restart) with an option of the build |
| [Images](../../building/application/OcreLibrary.md#images) | Your code pulls or loads them. Creating a container never downloads anything |
| Output of a container | By default, it goes to the standard output and the standard error of your application. You can choose other files. If the build has logs in RAM, which is possible on NuttX and Zephyr, the output of a detached container only goes there |
| Messages of Ocre | On Linux and NuttX, they go to the standard error of your application. On Zephyr, they are in its log |

## Limits

- There are no separate processes. So an error in the runtime engine ends your application, together with all the containers. On a device, it can crash everything. An error in a container only ends this container.
- Only one application can use a working directory at the same time. On NuttX, only one program of the device can use the library, so `ocred` cannot run next to it.

## Start here

The [mini](../../building/samples/mini.md) sample is the smallest application of this kind, and runs one container. The [demo](../../building/samples/demo.md) sample runs a few of them. These are [all the samples](../../containers/samples/README.md#firmware-samples). Then read how to use the [Ocre Library](../../building/application/OcreLibrary.md), and how to add it to the build of your application on [Linux](../../building/application/CustomLinuxApplication.md), [NuttX](../../building/application/CustomNuttxApplication.md) or [Zephyr](../../building/application/CustomZephyrApplication.md).
