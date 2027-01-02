<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Create and run containers

This page shows how to run any container: build an image, bring it to a device or to Linux, and run it.

You need Ocre: [install it on Linux](Packages.md), or use the [firmware](../building/samples/firmware.md) on a device. If you want to build an image, you also need some tools. The [Devcontainers](../building/Devcontainers.md) have all of them. The page for [Linux](../building/Linux.md#tools-for-ubuntu) explains how to install them without a Devcontainer.

## Build an image

The Ocre SDK has [examples of containers](../containers/samples/README.md#container-samples). It is a submodule of the `ocre-runtime` repository, in the directory `ocre-sdk`. Get all the submodules:

```sh
git submodule update --init --recursive
```

This page uses the example [filesystem](../containers/samples/filesystem.md). From the root of the `ocre-runtime` repository:

```sh
cd ocre-sdk/samples/filesystem
mkdir build
cd build
cmake ..
make
```

This compiles the program to `filesystem.wasm`, and puts it into the image `filesystem.tar`, both in this directory. The name of the image is `ghcr.io/project-ocre/samples/filesystem:latest`, because the project publishes it there. This page gives it the short name `filesystem`.

The examples use a [function for CMake](../containers/BuildingImages.md#with-cmake) for this. [Building images](../containers/BuildingImages.md) shows the other ways, for your own programs.

## Bring it to the device

There are three ways: push it to [a registry](#from-a-registry), load the file [on the device](#load-it-on-the-device), or put the image there when you [build Ocre](#with-the-build).

### From a registry

This is the usual way, as with Docker: the device needs no computer next to it, and gets updates in the same way. The name of the image must begin with your registry. [Log in](../containers/BuildingImages.md#push-it-to-a-registry), and push it with your own name instead of the one in the file. [`ocre-image`](../containers/BuildingImages.md#with-ocre-image) is a single file, which you can download alone:

```sh
ocre-image push filesystem.tar ghcr.io/user/filesystem:1.0
```

Then each device can download it. It needs a network and, for https, the certificate of the authority that the registry uses. Linux has the usual ones in the package `ca-certificates`, and the [firmware of a release](../building/samples/firmware.md#the-firmware-of-a-release) has some of them. If the image is private, use [`ocre login`](cli/ocre.md#ocre-login) there first:

```sh
ocre pull ghcr.io/user/filesystem:1.0
ocre image tag ghcr.io/user/filesystem:1.0 filesystem
```

The second command adds the short name, which the rest of this page uses.

To try this without an account, use your computer as [the registry](../containers/BuildingImages.md#a-registry-for-tests).

### Load it on the device

This needs no registry. On Linux:

```sh
ocre load -t filesystem filesystem.tar
```

On a device, download the file. This is the same with NuttX and Zephyr, and it also works on Linux. A device must have a network. Start a web server on your computer, in the directory of `filesystem.tar`:

```sh
python3 -m http.server 8000
```

Then load the image. Replace `<host-ip>` with the address of your computer. A firewall on the computer must not block the port 8000:

```sh
ocre load -t filesystem http://<host-ip>:8000/filesystem.tar
```

### With the build

The images that you give to the build of Ocre are then in the [state information](../how-it-works/StateInformation.md) directory, where `ocre` finds them. These commands are for the root of the `ocre-runtime` repository.

On Linux, use the `OCRE_PRELOADED_IMAGES` cmake variable:

```sh
mkdir build
cd build
cmake .. -DOCRE_PRELOADED_IMAGES=${PWD}/../ocre-sdk/samples/filesystem/build/filesystem.tar
make
```

This builds the library, the samples and the programs, and writes the image to the state information directory inside the build directory. There, the `ocre` program finds it, if you start it from the `build` directory, for example as `./src/programs/daemonless/ocre`.

For NuttX, give the image to the script that builds the [firmware sample](../building/samples/firmware.md#images-for-nuttx), with `-i`. This is for the simulator:

```sh
src/samples/firmware/nuttx/build.sh -i ocre-sdk/samples/filesystem/build/filesystem.tar sim
```

The image is a part of the firmware, which copies it to the flash when it starts. So [flash the firmware](../building/samples/firmware.md#flash-it-with-nuttx) as usual.

For Zephyr, use the same variable as on Linux for the [firmware sample](../building/samples/firmware.md#images-for-zephyr). This is also for the simulator:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/ -- -DOCRE_PRELOADED_IMAGES=${PWD}/ocre-sdk/samples/filesystem/build/filesystem.tar
```

The image is in the storage partition, which is not a part of the firmware. In the simulator, the build does everything. On a board, [flash both](../building/samples/firmware.md#flash-it-with-zephyr) with the file `merged.hex`. Some boards need [an option of the build](../building/Zephyr.md#mergedhex) to have it:

```sh
west flash --hex-file=build/zephyr/merged.hex
```

The image keeps its long name with the build. To use the short one of this page, add it with `ocre image tag ghcr.io/project-ocre/samples/filesystem:latest filesystem`.

## Run it

Check that the image is there:

```sh
ocre images
```

Run a container with it. This one needs the [capability](../containers/WritingContainers.md#capabilities) `filesystem`, for its files:

```sh
ocre run -k filesystem filesystem
```

[Images](Images.md) explains the names of images, and what to do if one is refused. The page of [`ocre`](cli/ocre.md) has all the commands and options. To write a container, check [Writing containers](../containers/WritingContainers.md).
