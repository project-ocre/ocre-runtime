<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# mini

This is the smallest program that uses the Ocre Library: it runs a single container. It is for Linux, NuttX and Zephyr. Read it, in `src/samples/mini/main.c`, to learn how to use the library.

The program has an image inside, as the content of a `.tar` file. By default, it is the one of `hello-world`, which prints a nice ASCII art. This is what the sample does:

1. It writes the content to a file in the [working directory](../../how-it-works/StateInformation.md), and loads it from there with `ocre_context_load_image()`, with the name `sample`. Then it removes the file.
2. It creates a container of the image `sample`, and runs it.

If there is already an image with the name `sample`, for example from an older version of the program, the new one replaces it.

It is possible to change which image is inside. Check [Customization](#customization).

[Flash and memory](../FlashAndMemory.md) has how much it needs on each board.

## Building and running

Instructions for building on the different platforms are provided below:

### Linux

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Building for Linux](../Linux.md) guide.

In Linux, the mini sample is part of the main library build.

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

Build ocre and the samples:

```sh
make
```

Run the mini sample:

```sh
./src/samples/mini/posix/ocre_mini
```

Note that this command should be run from the build directory
(i.e. the directory that contains `./src/ocre/var/lib/ocre/`).

### NuttX

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for NuttX described in the [Building for NuttX](../Nuttx.md) guide.

Build it from the root of the repository. This is for the simulator:

```sh
src/samples/mini/nuttx/build.sh sim
```

The last argument is the board. The boards, the options of the script and the result in `build/firmware` are the ones of the [firmware](firmware.md#build-it-for-nuttx) sample, because this script calls that one. The [page of each board](../Nuttx.md#boards) explains how to flash it, and how to connect to it.

On NuttX, the sample is a program of the shell, `ocre_mini`. Start the simulator, and run it:

```
$ build/firmware/nuttx
nsh> ocre_mini
```

`poweroff` ends the simulator.

The sample was run in the simulator and in QEMU. For the two real boards, it was only built.

This firmware has no network for the containers, and no downloads, to be as small as possible. If your container needs them, enable the [options](../application/NuttxConfiguration.md#features) again in a file for `-c`.

Only one program can use the Ocre Library at a time. So this firmware is the one of the firmware sample without `ocred` and the `ocre` command: at the start, it mounts the flash in `/data`, and then it is the shell.

The program is a NuttX application, in `src/samples/mini/nuttx/apps/examples/ocre_mini`. To use it in [your own system](../application/CustomNuttxApplication.md), copy this directory to `apps/examples`, and enable `CONFIG_OCRE_MINI`.

### Zephyr

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Building for Zephyr](../Zephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build it from the root of the repository. This is for the simulator:

```sh
west build -p always -b native_sim/native/64 src/samples/mini/zephyr/
west build -t run
```

The simulator ends together with the sample. For a [board](../Zephyr.md#boards), replace `native_sim/native/64` with its name, such as `pico_plus2/rp2350b/m33_0/w`.

#### Flashing

```sh
west flash
```

If you monitor the UART or console from your Zephyr board, you should get the execution output.

## What you see

Between the messages of Ocre, the output of the container:

```text
     _      _________  ___   ______________  ______  ____  __
    | | /| / / __/ _ )/ _ | / __/ __/ __/  |/  / _ )/ /\ \/ /
    | |/ |/ / _// _  / __ |_\ \_\ \/ _// /|_/ / _  / /__\  /
    |__/|__/___/____/_/ |_/___/___/___/_/  /_/____/____//_/
                                           powered by Ocre
```

Then the program ends. On Linux, its exit code is 0.

## Customization

The variable `OCRE_INPUT_FILE` chooses the image that the mini sample runs. It is a `.tar` file, which [`ocre-image`](../../containers/BuildingImages.md#convert-a-compiled-wasm-file) makes from a `.wasm` file.

For Linux:

```sh
cmake .. -DOCRE_INPUT_FILE=/absolute/path/to/my_image.tar
```

For NuttX, it is a variable of the environment:

```sh
OCRE_INPUT_FILE=/absolute/path/to/my_image.tar src/samples/mini/nuttx/build.sh <board>
```

For Zephyr:

```sh
west build -b <board> src/samples/mini/zephyr -- -DOCRE_INPUT_FILE=/absolute/path/to/my_image.tar
```

The path must be absolute. The sample gives the container no options. If something is missing that the image [needs](../../using/Images.md#what-an-image-needs), and it is not optional, the container is not created, and the sample prints what it is. Add it to the source code of the sample.

All the options of the build are in the pages for [Linux](../Linux.md#build-options), [NuttX](../Nuttx.md#build-options) and [Zephyr](../Zephyr.md#build-options).
