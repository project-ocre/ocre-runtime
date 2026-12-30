<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Quick start

This page is the shortest way to a running container on [Linux](#linux), [NuttX](#nuttx) and [Zephyr](#zephyr). You only need a computer: for NuttX and Zephyr, it uses their simulators.

## Linux

You need [Docker](https://docs.docker.com/engine/install/), or the [tools](../building/Linux.md#tools-for-ubuntu) and the [WASI SDK](../building/Linux.md#wasi-sdk) on your computer. This uses our image with all the tools:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
docker run --rm -it --init -v "$PWD:/ocre" -w /ocre ghcr.io/project-ocre/ocre-runtime/devcontainer-linux bash
```

Build Ocre, together with an image for a first container:

```sh
cmake -B build -DOCRE_SDK_PRELOADED_IMAGES=hello-world
make -C build -j4
cd build
alias ocre=./src/programs/daemonless/ocre
```

And run a first container. Its [image](Images.md) is already there, because the build has made it:

```sh
ocre run hello-world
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
/opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -o hello.wasm hello.c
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

Build the firmware, together with an image for a first container, and start it:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world sim /tmp/ocre
cd /tmp/ocre
firmware/nuttx
```

In the shell that appears:

```
nsh> ocre run hello-world
nsh> poweroff
```

`ocre load` can also download [images](Images.md#load-an-image-from-a-file) with http and https. The simulator uses the network of your computer. But [https is not secure](../building/boards/nuttx/simulator.md#limitations) there, so only use it for tests.

The flash of the simulator is the file `flash.bin` in this directory. So the images and the containers are still there when you start it again.

## Zephyr

This runs the firmware in the simulator of Zephyr, so you do not need a board. You need Docker, or a Linux computer with [the tools](../building/Zephyr.md#tools). This uses our image with all the tools. It is only for x86-64: on another processor, Docker has to emulate it, which is slower:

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

Build the firmware, together with an image for a first container, and start it:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DOCRE_SDK_PRELOADED_IMAGES=hello-world -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
west build -t run
```

In the shell that appears:

```
ocre:~$ ocre run hello-world
```

`ocre load` can also download [images](Images.md#load-an-image-from-a-file) with http and https. The last option of the build is for this: the simulator then uses the [network of your computer](../building/boards/zephyr/simulator.md#network). But [https is not secure](../building/boards/zephyr/simulator.md#limitations) there, so only use it for tests.

Ctrl-C ends the simulator. Its flash is the file `build/flash.bin`. So the images and the containers are still there when you start it again.

## What is next

- To use Ocre on a computer or a Raspberry Pi, with a service that starts the containers together with the system, install a [package](Packages.md) for Debian, Ubuntu, Raspberry Pi OS or Fedora. You can also run [Ocre in Docker and Podman](OciImage.md).
- To control the containers of another computer or of a device from yours, use [remote control](RemoteControl.md).
- To use it on a board, flash the [firmware of a release](../building/samples/firmware.md#the-firmware-of-a-release), or [build the firmware](../building/samples/firmware.md) for [NuttX](../building/samples/firmware.md#nuttx) or [Zephyr](../building/samples/firmware.md#zephyr).
- Read about [all the commands](cli/ocre.md).
- [Create and run containers](CreateAndRunContainers.md): build an image, bring it to a device or to Linux, and run it.
- [Images](Images.md): their names, how to get them, and what they need. If you know Docker or Podman, check [what is different](DifferencesFromDocker.md).
- [Write your own container](../containers/WritingContainers.md).
