<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Quick start

This page is the shortest way to a running container on [Linux](#linux), [NuttX](#nuttx) and [Zephyr](#zephyr). You only need a computer: for NuttX and Zephyr, it uses their simulators. If you have a board, start with [On a board](#on-a-board).

The first container is the same everywhere. Its image is one of [our samples](../containers/samples/README.md), in a public registry, so you need no account. `ocre run` downloads it if it is not there.

## Linux

You need [Docker](https://docs.docker.com/engine/install/), or the [tools](../building/Linux.md#tools-for-ubuntu) on your computer. Without Docker, [your own container](#your-own-container) also needs the [WASI SDK](../building/Linux.md#wasi-sdk). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-linux bash
```

Build Ocre:

```sh
cmake -B build
make -C build -j4
cd build
alias ocre=./src/programs/daemonless/ocre
```

And run a first container. Then see that it has ended, and that its [image](Images.md) is here now:

```sh
ocre run ghcr.io/project-ocre/samples/hello-world:0.9
ocre ps
ocre images
```

### Your own container

This needs no registry and no account. Write the program in the file `hello.c`:

```c
#include <stdio.h>

int main(void)
{
	printf("Hello from Ocre!\n");
	return 0;
}
```

Compile it, make an image of it, and run it:

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o hello.wasm hello.c
../ocre-sdk/tools/ocre-image build -t hello:1.0 -o hello.tar hello.wasm
ocre load hello.tar
ocre run --rm hello:1.0
```

The compiler makes `hello.wasm`, `ocre-image` makes the image `hello.tar` with the name `hello:1.0`, and `ocre load` gives it to Ocre. [Building images](../containers/BuildingImages.md) explains what else can be in it.

## NuttX

This runs the firmware in the simulator of NuttX, so you do not need a board. You need Docker, or a Linux computer with [the tools](../building/Nuttx.md#tools). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-nuttx bash
```

Build the firmware, and start it:

```sh
src/samples/firmware/nuttx/build.sh sim /tmp/ocre
cd /tmp/ocre
firmware/nuttx
```

In the shell that appears:

```
nsh> ocre run ghcr.io/project-ocre/samples/hello-world:0.9
nsh> ocre ps
nsh> poweroff
```

The simulator uses the network of your computer. But [https is not secure](../building/boards/nuttx/simulator.md#limitations) there, so only use it for tests.

The flash of the simulator is the file `flash.bin` in this directory. So the images and the containers are still there when you start it again, until you leave the container of Docker.

## Zephyr

This runs the firmware in the simulator of Zephyr, so you do not need a board. You need Docker, or a Linux computer with [the tools](../building/Zephyr.md#tools). This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/workspace/ocre-runtime" -w /workspace ghcr.io/project-ocre/ocre-runtime/devcontainer-zephyr bash
```

Get Zephyr. This takes some minutes. It is in the container of Docker, so it is gone when you leave it:

```sh
. /opt/zephyr-venv/bin/activate
west init -l ocre-runtime
west update
```

Build the firmware, and start it. With the last option, the simulator uses the [network of your computer](../building/boards/zephyr/simulator.md#network):

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
west build -t run
```

In the shell that appears:

```
ocre:~$ ocre run ghcr.io/project-ocre/samples/hello-world:0.9
ocre:~$ ocre ps
```

Between the commands, the simulator shows messages of its log. Lines such as `<err> fs: file open error (-2)` are not a problem: Ocre looks for a file that is not there yet.

[https is not secure](../building/boards/zephyr/simulator.md#limitations) in the simulator, so only use it for tests.

Ctrl-C ends the simulator. Its flash is the file `build/flash.bin`. So the images and the containers are still there when you start it again, until you leave the container of Docker.

## On a board

You do not have to build anything for these boards. Each has a page for NuttX and one for Zephyr. Both systems run the same containers.

| Board | Pages | What you need |
|-------|-------|---------------|
| Pimoroni Pico Plus 2 W | [With NuttX](../building/boards/nuttx/pico_plus2_w.md), [with Zephyr](../building/boards/zephyr/pico_plus2_w.md) | A serial adapter for 3.3 V, or a debug probe, because the console is not in the USB connector |
| Espressif ESP32-S3-DevKitC-1 | [With NuttX](../building/boards/nuttx/esp32s3_devkitc.md), [with Zephyr](../building/boards/zephyr/esp32s3_devkitc.md) | The right module. Its name is on the metal cover: `N32R8V` for NuttX, and any name with `R8` for Zephyr. For the others, build the firmware as the page explains |

You also need a Wi-Fi network with 2.4 GHz and WPA2.

**If a Pico Plus 2 W had our firmware with the other system before,** first read the section "Flash" of its page. Otherwise, the new system can find damaged files.

1. Download the [firmware of a release](../building/samples/firmware.md#the-firmware-of-a-release) for your board, and flash it. The file `README.txt` in it explains how.
2. Connect to the console of the board. Its page above says how.
3. Join your Wi-Fi network. With NuttX:

   ```
   nsh> ifup wlan0
   nsh> wapi psk wlan0 "PASSWORD" 3 2
   nsh> wapi essid wlan0 "NETWORK" 1
   nsh> renew wlan0
   ```

   If the last command fails, the board is not connected yet. Then repeat the last two.

   With Zephyr:

   ```
   ocre:~$ wifi connect -s "NETWORK" -k 1 -p "PASSWORD"
   ocre:~$ net ipv4
   ```

   The board has an address after some seconds, which `net ipv4` shows after `DHCP`. If there is none after 20 seconds, type `wifi disconnect`, and connect again.

4. Run the container:

   ```
   ocre run ghcr.io/project-ocre/samples/hello-world:0.9
   ```

After a restart, the image and the containers are still on the board. But it does not join the network by itself, so repeat step 3. With Zephyr, your own firmware can also save the password, on the [Pico Plus 2 W](../building/boards/zephyr/pico_plus2_w.md#save-the-password) and on the [ESP32-S3](../building/boards/zephyr/esp32s3_devkitc.md#save-the-password).

## What is next

- To use Ocre on a computer or a Raspberry Pi, with a service that starts the containers together with the system, install a [package](Packages.md) for Debian, Ubuntu, Raspberry Pi OS or Fedora. You can also run [Ocre in Docker and Podman](OciImage.md).
- To control the containers of another computer or of a device from yours, use [remote control](RemoteControl.md).
- To put other things in the firmware of a board, [build it](../building/samples/firmware.md) for [NuttX](../building/samples/firmware.md#nuttx) or [Zephyr](../building/samples/firmware.md#zephyr).
- Read about [all the commands](cli/ocre.md).
- [Create and run containers](CreateAndRunContainers.md): build an image, bring it to a device or to Linux, and run it.
- [Images](Images.md): their names, how to get them, and what they need. If you know Docker or Podman, check [what is different](DifferencesFromDocker.md).
- Run the other [samples](../containers/samples/README.md), for example to blink a LED, and then [write your own container](../containers/WritingContainers.md).
