<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# demo

The demo sample will run a few scenarios in a sequential demonstration. It is for Linux, NuttX and Zephyr. Read it, in `src/samples/demo/main.c`, to learn how to give capabilities and volumes to containers, and how to kill them and wait for them.

Currently it will run containers of these images, in this order:

1. `hello-world`
    - Prints a nice ASCII art

2. `filesystem`
    - Writes and reads files in its own root directory

3. `shared-filesystem-writer`, and then `shared-filesystem-reader`
    - The second one reads what the first one wrote in a volume that both have

4. `sleep5_return0`
    - Is killed after 2 seconds, before it ends by itself

It requires the [state information](../../how-it-works/StateInformation.md) directory
to load the images from.

[Flash and memory](../FlashAndMemory.md) has how much it needs on each board.

## Building and running

Instructions for building on the different platforms are provided below:

### Linux

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Building for Linux](../Linux.md) guide.

In Linux, the demo sample is in the same build as the library, but it is only built on request, together with its images. This needs the `ocre-sdk` submodule and the [WASI SDK](../Linux.md#wasi-sdk).

From the root of the repository, or from anywhere else, create build directory:

```sh
mkdir build
cd build
```

Configure the Ocre Library build:

```sh
cmake ..
```

Make sure `..` points to the root of the ocre-runtime source tree.

Build the demo sample and its images:

```sh
make ocre_demo
```

Run the demo sample:

```sh
./src/samples/demo/posix/ocre_demo
```

Note that this command should be run from the build directory
(i.e. the directory that contains `./src/ocre/var/lib/ocre/`, with the images).

### NuttX

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for NuttX described in the [Building for NuttX](../Nuttx.md) guide.

Build it from the root of the repository. This is for the simulator:

```sh
src/samples/demo/nuttx/build.sh sim
```

The script works as the one of the [mini sample](mini.md#nuttx), with the same boards and options. Here too, the sample is a program of the shell, `ocre_demo`, in a firmware without `ocred`. Start the simulator, and run it:

```
$ build/firmware/nuttx
nsh> ocre_demo
```

The images are a part of the firmware. When it starts, it loads them into the flash, in `/data/ocre`, if they are not there yet. So there is nothing else to flash.

The sample was run in the simulator and in QEMU. For the two real boards, it was only built.

The program is a NuttX application, in `src/samples/demo/nuttx/apps/examples/ocre_demo`. To use it in [your own system](../application/CustomNuttxApplication.md), copy this directory to `apps/examples`, enable `CONFIG_OCRE_DEMO`, and [load](../../using/Images.md#load-an-image-from-a-file) the images.

### Zephyr

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Building for Zephyr](../Zephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build it from the root of the repository. This is for the simulator:

```sh
west build -p always -b native_sim/native/64 src/samples/demo/zephyr/
west build -t run
```

The simulator ends together with the sample. For a [board](../Zephyr.md#boards), replace `native_sim/native/64` with its name, such as `b_u585i_iot02a`. For the Pico Plus 2 W, also add the option that puts the images in the [file to flash](#flashing):

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/demo/zephyr/ -- -DCONFIG_OCRE_MERGE_HEX=y
```

#### Flashing

This sample loads its images from the state information directory, which is `/lfs/ocre` on Zephyr. So the images have to be in the storage partition. `west flash` alone only writes the application, and then the demo fails.

The first time, flash the file with both, as [merged.hex](../Zephyr.md#mergedhex) explains:

```sh
west flash --hex-file build/zephyr/merged.hex
```

For the ESP32-S3, use `west flash --bin-file build/zephyr/merged.bin`. The Pico Plus 2 W needs [a debug probe](../boards/zephyr/pico_plus2_w.md#with-a-debug-probe) for this.

After this, `west flash` is enough. The output of the demo is in the console of the board.

## What you see

The output of each container, between the messages of Ocre. After each one, the demo says how it ended:

```text
hello-world exited with code 0
filesystem exited with code 0
shared-filesystem-writer exited with code 0
shared-filesystem-reader exited with code 0
sleep5_return0 terminated by signal 9
Demo completed successfully
```

The signal 9 is right: the demo kills this container. If an image is missing, or if a container cannot start, the last line is not there.

## Customization

You can choose the images that the build puts in the [state information](../../how-it-works/StateInformation.md) directory. On Linux and Zephyr, use these variables. Both can be used together:

- `OCRE_PRELOADED_IMAGES`: a list of image files (`.tar`), with absolute paths. [`ocre-image`](../../containers/BuildingImages.md#with-ocre-image) makes them.
- `OCRE_SDK_PRELOADED_IMAGES`: a list of examples from ocre-sdk. The build compiles them, and makes an image with the same name, such as `webserver`.

For example, on Linux. The `"` are needed because of the `;` in the lists:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=webserver;filesystem" "-DOCRE_PRELOADED_IMAGES=/absolute/path/to/image1.tar;/absolute/path/to/image2.tar"
```

On NuttX, the option `-i` of the script adds an image: the name of an example from ocre-sdk, or the path of a `.tar` file. It can be used several times:

```sh
src/samples/demo/nuttx/build.sh -i webserver -i /absolute/path/to/image1.tar <board>
```

The demo does not run these images by itself. Change its source code to run them.

All the options of the build are in the pages for [Linux](../Linux.md#build-options), [NuttX](../Nuttx.md#build-options) and [Zephyr](../Zephyr.md#build-options).
