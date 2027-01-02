<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# QEMU with NuttX

You do not need a board to try Ocre on NuttX. QEMU emulates a computer with an Arm processor, so it runs the same kind of code as a board. The simulator, [`sim`](simulator.md), is quicker to build and to debug, but it is a program for your computer.

| | |
|---|---|
| Name in NuttX | `qemu-armv7a` |
| What it is | An emulated computer with an Arm Cortex-A7 |
| Samples | [`firmware`](../../samples/firmware.md), [`mini`](../../samples/mini.md#nuttx) and [`demo`](../../samples/demo.md#nuttx) |
| Memory | 128 MB, in one heap for NuttX and for the containers |
| Images, volumes and containers | A flash of 64 MB with littlefs. **Without a [file](#keep-the-flash), everything is lost at the end** |
| Network | An own one, inside of QEMU. There, your computer is `10.0.2.2` |

A second board in QEMU, `mps2-an521` with an Arm Cortex-M33, is only used for the [tests of the library](../../../contributing/tests/SystemTests.md#nuttx), because NuttX has no driver for its network.

The same for Zephyr is [QEMU with Zephyr](../zephyr/qemu.md).

## Build

**QEMU has to be version 9.2 or newer,** as in the [Devcontainer for NuttX](../../Devcontainers.md). Ubuntu 24.04 has version 8.2: with it, larger files, such as images, cannot be written to the flash.

Follow [Building for NuttX](../../Nuttx.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with an image to try it:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world qemu-armv7a
```

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built and started in the same way, each with its own script. They have the same flash, but not `ocred`. In `mini`, the containers have no network.

## Start

Start it from the root of the repository:

```sh
qemu-system-arm -M virt,virtualization=off,gic-version=2 -cpu cortex-a7 -m 128 -nographic \
    -global virtio-mmio.force-legacy=false -netdev user,id=net \
    -device virtio-net-device,netdev=net,bus=virtio-mmio-bus.0 \
    -device virtio-rng-device,bus=virtio-mmio-bus.1 -kernel build/firmware/nuttx
```

The last device gives the random numbers of your computer to NuttX, for [https](#network) and for keys. If it is missing, the firmware says so when it starts. Then https, the SSH server and containers without a name do not work, because there are no random numbers at all.

There is no serial port: the console is the terminal where you started it. This is the shell of NuttX. `ocred` is already running:

```
Ocre daemon started, listening on '/var/run/ocre.sock'

NuttShell (NSH)
nsh> ocre run hello-world
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic](../../../using/modes/monolithic.md#on-nuttx) has what is different from Linux.

To end QEMU, type Ctrl-A, and then X.

## Keep the flash

Without a file for the flash, it is empty each time. To keep the images, the volumes and the [containers](../../../using/modes/monolithic.md#after-a-restart), create a file once. It must have exactly 64 MB:

```sh
dd if=/dev/zero bs=1M count=64 | tr '\000' '\377' > flash.bin
```

Then add this option to the command above:

```sh
-drive if=pflash,unit=1,format=raw,file=flash.bin
```

The images of the build are only written if there is none with the same name yet. So create the file again if you have changed one of them.

## LED and button

There is no real LED or button, but there are two [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `sw0`, as on a board. They are connected: the button is pressed while the LED is on. So one container can wait for what another one does:

```
nsh> ocre run -d -D /dev/button=gpio,name=sw0,edge=rising button:1.0
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

Both programs are in the [examples](../../../using/vfs/drivers/gpio.md#examples) of the driver.

## Network

QEMU has its own network, where your computer is `10.0.2.2`.

It can also use the servers in the internet, with their names. With https, it trusts the [authorities of a release](../../samples/firmware.md#the-firmware-of-a-release), so images can come from `ghcr.io`, for example. To trust others, [choose them](../../samples/firmware.md#https-with-nuttx) when you build it.

```
nsh> ocre run ghcr.io/project-ocre/samples/hello-world:0.9
```

To load an [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built, from a web server on your computer:

```
nsh> ocre load http://10.0.2.2:8000/hello.tar
```

A registry on your computer also works, such as [`ocre-image serve`](../../../containers/BuildingImages.md#a-registry-for-tests), with `ocre pull --plain-http`.

Nobody can connect to QEMU, unless you forward a port with the option [`hostfwd`](https://www.qemu.org/docs/master/system/devices/net.html). For example, for a second terminal with [SSH](../../../using/RemoteShell.md#nuttx), replace `-netdev user,id=net` with this:

```sh
-netdev user,id=net,hostfwd=tcp:127.0.0.1:2222-:2222
```

Then connect to the port of your computer:

```sh
ssh -p 2222 USER@127.0.0.1
```

It is the same for a container that is a server, and for the [remote control](../../../using/RemoteControl.md#nuttx-and-zephyr), which has the port 7376. Its key is in the flash, so this also needs [a file for the flash](#keep-the-flash). To forward both ports:

```sh
-netdev user,id=net,hostfwd=tcp:127.0.0.1:2222-:2222,hostfwd=tcp:127.0.0.1:7376-:7376
```

Then control it from your computer with `ocre -H tcp://127.0.0.1:7376 -K ocre.key ps`.

## Test

CI uses `qemu-armv7a` for the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-nuttx) of the `firmware` sample, and `mps2-an521` for the [system tests on NuttX](../../../contributing/tests/SystemTests.md#nuttx). The links explain how to run them on your computer.

## Limitations

- There is no hardware: no sensors, and no LED and button except for the two connected pins.
