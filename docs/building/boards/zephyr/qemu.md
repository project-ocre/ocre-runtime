<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# QEMU with Zephyr

You do not need a board to try Ocre on Zephyr. QEMU emulates a computer with an Arm processor, so it runs the same kind of code as a board. The simulator, [`native_sim`](simulator.md), is quicker to build and to debug, but it is a program for your computer.

| | |
|---|---|
| Name in Zephyr | `mps2/an521/cpu0` |
| What it is | An emulated computer with an Arm Cortex-M33 |
| Samples | [`firmware`](../../samples/firmware.md) |
| Memory | The one of the emulated board |
| Images, volumes and containers | A flash of 8 MB with littlefs. **It is in the RAM, so everything is lost at the end** |
| Network | An own one, inside of QEMU. There, your computer is `10.0.2.2` |

The same for NuttX is [QEMU with NuttX](../nuttx/qemu.md).

## Build

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with an image to try it:

```sh
west build -p always -b mps2/an521/cpu0 src/samples/firmware/zephyr/ -- -DOCRE_SDK_PRELOADED_IMAGES=hello-world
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

ocre:~$ ocre run hello-world
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic](../../../using/modes/monolithic.md#on-zephyr) has what is different from Linux.

To end QEMU, type Ctrl-A, and then X.

## Keep the flash

QEMU uses the file `build/flash.bin` again the next time. So the images, the volumes and the [containers](../../samples/firmware.md#after-a-restart-of-the-device) are still there, as on a real board. To begin again, build the firmware again with `-p always`, which removes the build directory. If you only change the images of the build, the file is also new.

## LED and button

There is no real LED or button, but the board has two [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `led1`. So a container can [blink](../../../using/vfs/drivers/gpio.md#blink) a LED that nobody can see. There is no button that a container could use.

## Network

QEMU has its own network, where your computer is `10.0.2.2`.

It can also use the servers in the internet, with their names. With https, it trusts the [authorities of a release](../../samples/firmware.md#the-firmware-of-a-release), so images can come from `ghcr.io`, for example. To trust others, [choose them](../../samples/firmware.md#https-with-zephyr) when you build it. **https is not secure here,** as the firmware says when it starts: check the [limitations](#limitations).

```text
ocre:~$ ocre run ghcr.io/project-ocre/samples/hello-world:0.9
```

To load an [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built, from a web server on your computer:

```text
ocre:~$ ocre load http://10.0.2.2:8000/hello.tar
```

A registry on your computer also works, such as [`ocre-image serve`](../../../containers/BuildingImages.md#a-registry-for-tests), with `ocre pull --plain-http`.

Nobody can connect to QEMU, unless a port is forwarded with the option [`hostfwd`](https://www.qemu.org/docs/master/system/devices/net.html), in `CONFIG_NET_QEMU_USER_EXTRA_ARGS`. The sample forwards these ports of your computer:

- 2223, for a second terminal with [SSH](../../../using/RemoteShell.md#zephyr).
- 7376, for the [remote control](../../../using/RemoteControl.md#nuttx-and-zephyr), with `ocre -H tcp://127.0.0.1:7376`. It needs a file with a key in the flash.
- 2324, for a container that is a server on the port 2324, with TCP or UDP.

Only programs of your own computer can use them, because they are forwarded from `127.0.0.1`.

## Test

CI uses QEMU for the [system tests on Zephyr](../../../contributing/tests/SystemTests.md#zephyr), and for the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-zephyr) of the `firmware` sample. The second link explains how to run them on your computer.

## Limitations

- There is no hardware: no sensors, no button, and no LED except for the two emulated pins.
- QEMU has no source of random numbers for this board, so others can predict them. With https and the [remote control](../../../using/RemoteControl.md), somebody in the network could then read and change everything, and others can also predict the key of the SSH server. So only use these for tests. The driver [`random`](../../../using/vfs/drivers/random.md) only works with `nowait`. [QEMU with NuttX](../nuttx/qemu.md) has good random numbers.
