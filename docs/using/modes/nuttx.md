<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Monolithic for NuttX

On NuttX, the program `ocred` has all the containers, and the `ocre` command controls it. [Monolithic](monolithic.md) explains how this works, and what is different from Linux. This page has what is only on NuttX.

To get it, use our [firmware](../../building/samples/firmware.md), or [add it to your own system](../../building/application/CustomNuttxApplication.md).

The threads and the files of a program of NuttX end with it. So the containers have to belong to a program that does not end, and this is `ocred`. It is not the [daemon for Linux](daemon.md), which has the same name: that one starts a process for each container.

## ocred

Our firmware starts it. In your own system, start it once, before the first `ocre` command:

```text
nsh> ocred &
```

| Option | What it does |
|--------|--------------|
| `-w WORKDIR` | The [working directory](../../how-it-works/StateInformation.md). The default is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` |
| `-h` | Shows the options |

It writes its messages, such as the problems of the system, to the terminal where it was started. If a command fails, `ocre` itself says why. To stop it, use `pkill -15 ocred`, or Ctrl-C if you started it without `&`. If somebody is downloading an image, it waits until this is finished. Do not use another signal, because then NuttX does not get back the memory of the containers.

## After a restart

If only `ocred` was stopped, it is the same as [after a restart of the device](../../building/samples/firmware.md#after-a-restart-of-the-device): when `ocred` starts again, the containers are still there, and the ones that should run start after 5 seconds.

This needs a working directory in the flash, and not in RAM. **We test it with littlefs, and recommend it.** Its files are complete also if the power is lost at any moment. Other file systems of NuttX can work, but FAT, for example, can be damaged by a loss of power.

If a container is shown as `ERROR`, `ocred` writes the reason to its terminal.

## Files and pipes

The input and the output of a command can be files and other programs, [as on Linux](daemon.md#input-and-output-of-the-containers):

```text
nsh> ocre run cat.wasm < input.txt > output.txt
nsh> cat input.txt | ocre run cat.wasm | ocre run count.wasm
```

Pipes need `CONFIG_NSH_PIPELINE=y`. The version of NuttX that we test has these bugs in its shell. Our builds correct them, with [patches](../../contributing/BuildSystemNuttx.md#changes-in-nuttx). Without the patches:

- `2> FILE` and `2>&1` have no effect for programs that are a part of the firmware, such as `ocre`.
- In `a | b`, `a` is not told when `b` ends. For example, `yes | head -n 1` leaves `yes` there forever.
- In `a < FILE | b`, `b` also reads `FILE`, and not the output of `a`. It is the same with `>` and `2>`.

## Ctrl-C and Ctrl-D

They do the same [as on Linux](daemon.md#ctrl-c), in the serial console and with SSH, also if the command is a part of a pipeline. There are two differences: the exit status after Ctrl-C is 1, and `ocred` finishes a download, although you get the shell back at once. Ctrl-C needs some [options](../../building/application/NuttxConfiguration.md#the-ocre-command) of NuttX, which our firmware has.

## SSH

With SSH, you can use the shell over the network. **Our [firmware](../../building/samples/firmware.md) for the boards has an SSH server, `dropbear`.** There is no user in it, so nobody can log in until you create one. You can also build it [without SSH](../../building/samples/firmware.md#without-ssh). In your own system, [enable it](../../building/application/NuttxConfiguration.md#ssh) in the configuration.

First create a user in the serial console, once. The password needs at least 8 characters, with an uppercase letter, a lowercase letter, a digit and a special character:

```text
nsh> useradd USER PASSWORD
```

Then connect the device to the network, and start the server, after each restart:

```text
nsh> dropbear &
```

In your own system, it can also [start with the shell](../../building/application/NuttxConfiguration.md#ssh).

Now use it from your computer. The port is 2222 by default:

```sh
ssh -p 2222 USER@ADDRESS
```

This is the same shell as in the console, and both can be used at the same time.

To copy a file to the device, use `scp` with the option `-O`. For example, this adds an image, without `ocre pull`:

```sh
scp -O -P 2222 hello-world.wasm USER@ADDRESS:/data/ocre/images/
```

- Only one user can be connected at a time.
- Only passwords are possible, and no public keys.
- The server creates its own key when it starts for the first time. **On the ESP32-S3, connect the Wi-Fi before that,** because the chip only has good random numbers while its radio is on. The key and the passwords are in [two files](../../building/application/NuttxConfiguration.md#ssh) in the flash. The passwords are not readable there.
- If you have forgotten the password, remove the file with the passwords in the console, and create the user again.
- To stop the server, type `pkill -15 dropbear` in the console. You can start it again with `dropbear &`, except in the [simulator](../../building/boards/nuttx/simulator.md#limitations).
- It has a [cost](../../building/application/NuttxConfiguration.md#ssh): flash, and memory while the server runs.
- In the simulator and in QEMU, others can [predict the key](../../building/application/NuttxConfiguration.md#ssh) of the server, because there are no good random numbers. Only use the server for tests there.

### If the connection is lost

This is different from Linux, because NuttX does not tell the command that its terminal is gone:

| Command | What happens |
|---------|--------------|
| `ocre attach` | It ends, and the container keeps running |
| `ocre run` and `ocre start` | A container that reads its input gets the end of it. Another one continues |
| `ocre logs -f` and `ocre wait` | They continue until the container ends |
| `ocre stop` and `ocre pull` | They finish |

A command that continues still counts for [`CONFIG_OCRE_MAX_COMMANDS`](../../building/application/NuttxConfiguration.md#the-ocre-command). To end one, log in again:

- `ocre kill` ends the container, and all the commands that wait for it.
- `pkill -15 ocre` ends all the `ocre` commands, as Ctrl-C does. So it also kills the containers of `ocre run`, but not the detached ones.

To use a container for a long time over the network, start it with `-d`.

## Your own programs

Another application of the device can control the containers too, with the [client library](../../building/application/ClientLibrary.md#nuttx).
