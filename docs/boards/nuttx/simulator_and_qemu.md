<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# NuttX in the simulator and in QEMU

You do not need a board to try the [firmware](../../samples/firmware.md#nuttx) for NuttX. There are two ways, both on Linux:

| | Simulator | QEMU |
|---|---|---|
| Name in NuttX | `sim` | `qemu-armv7a` |
| What it is | A program for Linux. It is the quickest to build and to debug | An emulated computer with an Arm Cortex-A7 |
| Memory | The one of your computer | 128 MB, in one heap for NuttX and for the containers |
| Images, volumes and containers | A flash of 16 MB with littlefs, in the file `flash.bin` | A flash of 64 MB with littlefs. **Without a [file](#keep-the-flash), everything is lost at the end** |
| Network | The one of your computer | An own one, inside of QEMU. There, your computer is `10.0.2.2` |

A second board in QEMU, `mps2-an521` with an Arm Cortex-M33, is only used for the [tests of the library](../../tests/SystemTests.md#nuttx), because NuttX has no driver for its network.

## Build

Use the [tools for NuttX](../../GetStartedNuttx.md#tools). QEMU has to be version 9.2 or newer, as in the [Devcontainer for NuttX](../../Devcontainers.md). Ubuntu 24.04 has version 8.2: with it, larger files, such as images, cannot be written to the flash. From the root of the repository, with an image to try it:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world sim
```

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built and started in the same way, each with its own script. They have the same flash and the same network, but not `ocred`.

## Start

```sh
build/firmware/nuttx
```

For QEMU, use `qemu-armv7a` instead of `sim` in the build, and start it with:

```sh
qemu-system-arm -M virt,virtualization=off,gic-version=2 -cpu cortex-a7 -m 128 -nographic \
    -global virtio-mmio.force-legacy=false -netdev user,id=net \
    -device virtio-net-device,netdev=net,bus=virtio-mmio-bus.0 -kernel build/firmware/nuttx
```

This is the shell of NuttX. `ocred` is already running:

```
Ocre daemon started, listening on '/var/run/ocre.sock'

NuttShell (NSH)
nsh> ocre run hello-world.wasm
```

To end the simulator, type `poweroff`. To end QEMU, type Ctrl-A, and then X.

## Keep the flash

The simulator creates the file `flash.bin` in the current directory, and uses it again the next time. So the images, the volumes and the [containers](../../programs/nuttx.md#after-a-restart) are still there, as on a real board. To begin again with an empty flash, delete the file.

The images of the build are only written if there is none with the same name yet. So also delete the file if you have changed one of them. The build option `CONFIG_OCRE_FIRMWARE_FLASH_FILE` is the name of the file, and `CONFIG_OCRE_FIRMWARE_FLASH_FILE_SIZE` its size.

For QEMU, create a file once. It must have exactly 64 MB:

```sh
dd if=/dev/zero bs=1M count=64 | tr '\000' '\377' > flash.bin
```

Then add this option to the command above:

```sh
-drive if=pflash,unit=1,format=raw,file=flash.bin
```

## LED and button

There are none, but the containers can use the [pins](../../vfs/drivers/gpio.md) `led0` and `sw0`, as on a board. They are connected: the button is pressed while the LED is on. So one container can wait for what another one does:

```
nsh> ocre run -d -D /dev/button=gpio,name=sw0,edge=rising button.wasm
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink.wasm
```

Both programs are in the [examples](../../vfs/drivers/gpio.md#examples) of the driver.

## Network

Download an image from a web server in your computer. In the simulator, it is `127.0.0.1`:

```
nsh> ocre pull http://127.0.0.1:8000/hello-world.wasm
```

In QEMU, use `10.0.2.2` instead.

The simulator only has sockets for TCP and UDP, without `ifconfig` and `ping`. A container that is a server uses the port of your computer. In QEMU, nobody can connect to a container, unless you forward the port with the option [`hostfwd`](https://www.qemu.org/docs/master/system/devices/net.html).

[SSH](../../programs/nuttx.md#ssh) starts a second terminal. In the simulator, it is the port 2222 of your computer. In QEMU, this port has to be forwarded too.

## Test

The [end-to-end tests](../../tests/SystemTests.md#on-nuttx) use this firmware.
