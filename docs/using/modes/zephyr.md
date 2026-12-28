<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Monolithic for Zephyr

On Zephyr, `ocre` is a command of the shell, and a thread of the firmware has all the containers. [Monolithic](monolithic.md) explains how this works, and what is different from Linux. This page has what is only on Zephyr.

To get it, use our [firmware](../../building/samples/firmware.md), or add the command to [your own application](../../building/application/CustomZephyrApplication.md#the-ocre-command).

There is nothing to start. The command is there as soon as the shell is ready.

## Shells

The command works in all the shells at the same time, such as the console, [telnet](../../building/samples/firmware.md#shells-of-zephyr) and MCUmgr. Each command answers in the shell where it was typed. While a container that is not detached runs, its shell cannot be used for anything else.

At most 4 commands can run at the same time. To change this, set [`CONFIG_OCRE_MAX_COMMANDS`](../../building/application/ZephyrConfiguration.md#limits).

With MCUmgr, there is no keyboard. So `ocre attach` and `ocre logs -f` are not possible, and Ctrl-C cannot end a command. Use another shell, for example for `ocre kill`.

## Input and output

- The output and the errors of a container both go to the shell. Files and pipes as input and output are not possible.
- A container that is not detached has no input, so it reads the end of the input at once. Create it with `-d -i`, and use [`ocre attach`](../cli/ocre.md#container-attach).

## Ctrl-C

It ends the commands that wait for a container, [as on Linux](daemon.md#ctrl-c). To notice it, such a command reads all the keys after its first second. So the other keys that you type are lost, and do not go to the next command.

A download with `ocre pull` cannot be interrupted.
