<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# QEMU with Zephyr

You do not need a board to try Ocre on Zephyr. QEMU emulates a computer with an Arm processor, so it runs the same kind of code as a board. The simulator, [`native_sim`](simulator.md), is quicker to build and to debug, but it is a program for your computer.

| | |
|---|---|
| Name in Zephyr | `mps2/an521/cpu0` |
| What it is | An emulated computer with an Arm Cortex-M33 |
| Samples | [`firmware`](../../samples/firmware.md), with the script of our tests |
| Memory | The one of the emulated board |
| Images, volumes and containers | A flash of 8 MB with littlefs. **It is in the RAM, so everything is lost at the end** |
| Network | An own one, inside of QEMU. There, your computer is `10.0.2.2` |

The same for NuttX is [QEMU with NuttX](../nuttx/qemu.md).

## Build

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. The sample has no files for this board, but the tests have them. Their script builds the same firmware, with a few more options. Run it from the directory of the west workspace, which is the parent of `ocre-runtime`, with an image to try it:

```sh
ocre-runtime/tests/system/cli/build.sh mps2/an521/cpu0 -DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm
```

[Images for Zephyr](../../samples/firmware.md#images-for-zephyr) has more about the images.

## Start

After the build, start QEMU from the same directory:

```sh
west build -t run
```

There is no serial port: the console is the terminal where you started it. This is the shell of Zephyr:

```text
*** Booting Zephyr OS build <version> ***

ocre:~$ ocre run hello-world.wasm
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic for Zephyr](../../../using/modes/zephyr.md) has what is different from Linux.

To end QEMU, type Ctrl-A, and then X.

## Keep the flash

This is not possible, because the flash is in the RAM. Each start begins with the images of the build, and without any containers and volumes.

## LED and button

There is no real LED or button, but the board has two [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `led1`. So a container can [blink](../../../using/vfs/drivers/gpio.md#blink) a LED that nobody can see. There is no button that a container could use.

## Network

QEMU has its own network, where your computer is `10.0.2.2`. For example, download an image from a web server on your computer:

```text
ocre:~$ ocre pull http://10.0.2.2:8000/hello-world.wasm
```

Nobody can connect to QEMU, unless a port is forwarded with the option [`hostfwd`](https://www.qemu.org/docs/master/system/devices/net.html), in `CONFIG_NET_QEMU_USER_EXTRA_ARGS`. The script forwards two ports of your computer:

- 2323, for a second terminal with [telnet](../../samples/firmware.md#shells-of-zephyr). It has no password.
- 2324, for a container that is a server on the port 2324.

Only programs of your own computer can use them, because they are forwarded from `127.0.0.1`.

## Test

CI uses QEMU for the [system tests on Zephyr](../../../contributing/tests/SystemTests.md#zephyr), and for the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-zephyr) of the `firmware` sample. The second link explains how to run them on your computer.

## Limitations

- There is no hardware: no sensors, no button, and no LED except for the two emulated pins.
- There is no source of random numbers in QEMU, so https is not secure. Only use it for tests.
