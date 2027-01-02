<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Simulator (sim) with NuttX

You do not need a board to try Ocre on NuttX. The simulator of NuttX is `sim`, a program for Linux that has NuttX inside. It is the quickest way to build and to debug. [QEMU](qemu.md) is slower, but runs the code for a real processor.

| | |
|---|---|
| Name in NuttX | `sim` |
| What it is | A program for Linux. The [NuttX documentation](https://nuttx.apache.org/docs/latest/platforms/sim/sim/boards/sim/index.html) has more about it |
| Samples | [`firmware`](../../samples/firmware.md), [`mini`](../../samples/mini.md#nuttx) and [`demo`](../../samples/demo.md#nuttx) |
| Memory | 64 MB for everything. `free` shows how much is left |
| Images, volumes and containers | A flash of 16 MB with littlefs, in the file `flash.bin` |
| Network | The one of your computer |

The same for Zephyr is [`native_sim`](../zephyr/simulator.md).

## Build

Follow [Building for NuttX](../../Nuttx.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with an image to try it:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world sim
```

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built and started in the same way, each with its own script. They have the same flash, but not `ocred`. In `mini`, the containers have no network.

## Start

Start it from the root of the repository:

```sh
build/firmware/nuttx
```

There is no serial port: the console is the terminal where you started it. This is the shell of NuttX. `ocred` is already running:

```
Ocre daemon started, listening on '/var/run/ocre.sock'

NuttShell (NSH)
nsh> ocre run hello-world
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic](../../../using/modes/monolithic.md#on-nuttx) has what is different from Linux.

To end the simulator, type `poweroff`.

## Keep the flash

The simulator creates the file `flash.bin` in the current directory, and uses it again the next time. So the images, the volumes and the [containers](../../../using/modes/monolithic.md#after-a-restart) are still there, as on a real board. To begin again with an empty flash, delete the file.

The images of the build are only written if there is none with the same name yet. So also delete the file if you have changed one of them. The build option `CONFIG_OCRE_FIRMWARE_FLASH_FILE` is the name of the file, and `CONFIG_OCRE_FIRMWARE_FLASH_FILE_SIZE` its size.

## LED and button

There is no real LED or button, but there are two [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `sw0`, as on a board. They are connected: the button is pressed while the LED is on. So one container can wait for what another one does:

```
nsh> ocre run -d -D /dev/button=gpio,name=sw0,edge=rising button:1.0
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

Both programs are in the [examples](../../../using/vfs/drivers/gpio.md#examples) of the driver.

## Network

The simulator uses the sockets of your computer. So `127.0.0.1` is your computer.

It finds the servers in the internet by their names, with the DNS servers in the file `/etc/resolv.conf` of your computer. It only reads the file when it starts. With https, it trusts the [authorities of a release](../../samples/firmware.md#the-firmware-of-a-release), so images can come from `ghcr.io`, for example. To trust others, [choose them](../../samples/firmware.md#https-with-nuttx) when you build it. **https is not secure here,** as the simulator says when it starts: check the [limitations](#limitations).

```
nsh> ocre run ghcr.io/project-ocre/samples/hello-world:0.9
```

To load an [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built, from a web server on your computer:

```
nsh> ocre load http://127.0.0.1:8000/hello.tar
```

A registry on your computer also works, such as [`ocre-image serve`](../../../containers/BuildingImages.md#a-registry-for-tests).

A container that is a server uses the port of your computer. There are only sockets for TCP and UDP, without `ifconfig` and `ping`.

For a second terminal, use [SSH](../../../using/RemoteShell.md#nuttx). Its port 2222 is a port of your computer:

```sh
ssh -p 2222 USER@127.0.0.1
```

## Test

CI uses `sim` for the [system tests on NuttX](../../../contributing/tests/SystemTests.md#nuttx), and for the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-nuttx) of the `firmware` sample. The second link explains how to run them on your computer.

## Limitations

- The simulator only runs on Linux.
- There is no hardware: no sensors, and no LED and button except for the two connected pins.
- There is no source of random numbers, so others can predict them. With https and the [remote control](../../../using/RemoteControl.md), somebody in the network could then read and change everything, and others can also predict the key of the SSH server. So only use these for tests. The driver [`random`](../../../using/vfs/drivers/random.md) only works with `nowait`. [QEMU](qemu.md) has good random numbers.
- If you stop the SSH server, it cannot start again until you restart the simulator.
