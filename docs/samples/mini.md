<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# mini sample

This is the smallest program that uses the Ocre Library: it runs a single container. It is for Linux, Zephyr and NuttX. Read it, in `src/samples/mini/main.c`, to learn how to use the library.

This sample will create the image `sample.wasm` in the state information directory (`/lfs/ocre/images/sample.wasm` in Zephyr, `/data/ocre/images/sample.wasm` in NuttX) if it does not exist. Then it will execute this container, which prints a nice ASCII art.

If the file already exists, it is not replaced. So, to run a different container, delete the old file first.

It does not require the preloading of any other containers in the state information
directory because the container, which is `hello-world.wasm` by default, is hardcoded.

It is possible to customize what container is hardcoded and created. Check [Customization](#customization).

## Building and running

Instructions for building on the different platforms are provided below:

### Linux

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Get Started with Linux](../GetStartedLinux.md) guide.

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
(i.e. the directory that contains `./src/ocre/var/lib/ocre/images/`).

### Zephyr

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Get Started with Zephyr](../GetStartedZephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build the firmware image, from the root of the repository, with:

```sh
west build -p always -b b_u585i_iot02a src/samples/mini/zephyr/
```

You can also replace `b_u585i_iot02a` with another board. For `native_sim/native/64`, there is nothing to flash: run it with `west build -t run`.

#### Flashing

```sh
west flash
```

If you monitor the UART or console from your Zephyr board, you should get the execution output.

### NuttX

Use the [tools for NuttX](../GetStartedNuttx.md#tools). Build it from the root of the repository. This is for the simulator:

```sh
src/samples/mini/nuttx/build.sh sim
```

The last argument is the board. The boards, the options of the script and the result in `build/firmware` are the ones of the [firmware](firmware.md#nuttx) sample, because this script calls that one. The [page of each board](../GetStartedNuttx.md#boards) explains how to flash it, and how to connect to it.

On NuttX, the sample is a program of the shell, `ocre_mini`. Start the simulator, and run it:

```
$ build/firmware/nuttx
nsh> ocre_mini
```

`poweroff` ends the simulator.

The sample was run in the simulator and in QEMU. For the two real boards, it was only built.

This firmware has no network for the containers, and no downloads, to be as small as possible. If your container needs them, enable the [options](../GetStartedNuttx.md#options) again in a file for `-c`.

Only one program can use the Ocre Library at a time. So this firmware is the one of the firmware sample without `ocred` and the `ocre` command: at the start, it mounts the flash in `/data`, and then it is the shell.

The program is a NuttX application, in `src/samples/mini/nuttx/apps/examples/ocre_mini`. To use it in [your own system](../GetStartedNuttx.md#add-it-to-your-own-system), copy this directory to `apps/examples`, and enable `CONFIG_OCRE_MINI`.

## Customization

It is possible to customize the container executed by mini sample through the `OCRE_INPUT_FILE` variable.

For Zephyr:

```sh
west build -b <board> src/samples/mini/zephyr -- -DOCRE_INPUT_FILE=/absolute/path/to/my_container.wasm
```

For Linux:

```sh
cmake .. -DOCRE_INPUT_FILE=/absolute/path/to/my_container.wasm
```

For NuttX, it is a variable of the environment:

```sh
OCRE_INPUT_FILE=/absolute/path/to/my_container.wasm src/samples/mini/nuttx/build.sh <board>
```

Note that the path to the container file must be absolute.

And this container will be executed by the sample application.

Also, please note that if the container requires [capabilities](../WritingContainers.md#capabilities), they should be added
to the source code of this sample.

For more information about build customization, please refer to the [Linux Build System](../BuildSystemLinux.md) or [Zephyr Build System](../BuildSystemZephyr.md) documentation, or to the [script for NuttX](firmware.md#nuttx).
