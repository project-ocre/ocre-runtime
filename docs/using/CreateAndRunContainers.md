<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Create and run containers

This page shows how to run any container: build an image, bring it to a device or to Linux, and run it.

You need Ocre: [install it on Linux](Packages.md), or use the [firmware](../building/samples/firmware.md) on a device. If you want to build an image, you also need some tools. The [Devcontainers](../building/Devcontainers.md) have all of them. The page for [Linux](../building/Linux.md#tools-for-ubuntu) explains how to install them without a Devcontainer.

## Build an image

The [Ocre SDK](https://github.com/project-ocre/ocre-sdk) has examples of containers. It is a submodule of the `ocre-runtime` repository, in the directory `ocre-sdk`. Get all the submodules:

```sh
git submodule update --init --recursive
```

This page uses the example `filesystem`. From the root of the `ocre-runtime` repository:

```sh
cd ocre-sdk/generic/filesystem
mkdir build
cd build
cmake ..
make
```

The image is now the file `filesystem.wasm` in this directory.

## Bring it to the device

There are two ways: put the image there when you [build Ocre](#with-the-build), or download it [from a web server](#from-a-web-server) while Ocre runs.

### With the build

The images that you give to the build of Ocre are then in the [state information](../how-it-works/StateInformation.md) directory, where `ocre` finds them. These commands are for the root of the `ocre-runtime` repository.

On Linux, use the `OCRE_PRELOADED_IMAGES` cmake variable:

```sh
mkdir build
cd build
cmake .. -DOCRE_PRELOADED_IMAGES=${PWD}/../ocre-sdk/generic/filesystem/build/filesystem.wasm
make
```

This builds the library, the samples and the programs, and copies the image to the state information directory inside the build directory. There, the `ocre` program finds it, if you start it from the `build` directory, for example as `./src/programs/daemonless/ocre`.

For NuttX, give the image to the script that builds the [firmware sample](../building/samples/firmware.md#images-for-nuttx), with `-i`. This is for the simulator:

```sh
src/samples/firmware/nuttx/build.sh -i ocre-sdk/generic/filesystem/build/filesystem.wasm sim
```

The image is a part of the firmware, which copies it to the flash when it starts. So [flash the firmware](../building/samples/firmware.md#flash-it-with-nuttx) as usual.

For Zephyr, use the same variable as on Linux for the [firmware sample](../building/samples/firmware.md#images-for-zephyr). This is also for the simulator:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/ -- -DOCRE_PRELOADED_IMAGES=${PWD}/ocre-sdk/generic/filesystem/build/filesystem.wasm
```

The image is in the storage partition, which is not a part of the firmware. In the simulator, the build does everything. On a board, [flash both](../building/samples/firmware.md#flash-it-with-zephyr) with the file `merged.hex`:

```sh
west flash --hex-file=build/zephyr/merged.hex
```

### From a web server

This is the same on Linux, NuttX and Zephyr. A device must have a network. Start a web server on your computer, in the directory of `filesystem.wasm`:

```sh
python3 -m http.server 8000
```

Then download the image. Replace `<host-ip>` with the address of your computer. A firewall on the computer must not block the port 8000:

```sh
ocre pull http://<host-ip>:8000/filesystem.wasm
```

## Run it

Check that the image is there:

```sh
ocre images
```

Run a container with it. This one needs the [capability](../containers/WritingContainers.md#capabilities) `filesystem`, for its files:

```sh
ocre run -k filesystem filesystem.wasm
```

The page of [`ocre`](cli/ocre.md) has all the commands and options. To write a container, check [Writing containers](../containers/WritingContainers.md).
