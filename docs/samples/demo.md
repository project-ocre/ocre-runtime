<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# demo sample

The demo sample will run a few scenarios in a sequential demonstration. It is for Linux, Zephyr and NuttX. Read it, in `src/samples/demo/main.c`, to learn how to give capabilities and volumes to containers, and how to kill them and wait for them.

Currently it will run the following scenarios in order:

1. `hello-world.wasm`
    - Prints a nice ASCII art

2. `filesystem.wasm`
    - Writes and reads files in its own root directory

3. `shared-filesystem-writer.wasm`, and then `shared-filesystem-reader.wasm`
    - The second one reads what the first one wrote in a volume that both have

4. `sleep5_return0.wasm`
    - Is killed after 2 seconds, before it ends by itself

It requires the [state information](../StateInformation.md) directory
to load the images from.

## Building and running

Instructions for building on the different platforms are provided below:

### Linux

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Linux described in the [Get Started with Linux](../GetStartedLinux.md) guide.

In Linux, the demo sample is in the same build as the library, but it is only built on request, together with its images. This needs the `ocre-sdk` submodule and the [WASI SDK](../NativeBuild.md#wasi-sdk).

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
(i.e. the directory that contains files in the relative path `./src/ocre/var/lib/ocre/images/`).

### Zephyr

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Get Started with Zephyr](../GetStartedZephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build the firmware image, from the root of the repository, with:

```sh
west build -p always -b b_u585i_iot02a src/samples/demo/zephyr/
```

You can also replace `b_u585i_iot02a` with another board. For `native_sim/native/64`, there is nothing to flash: run it with `west build -t run`.

#### Flashing

This sample loads its images from the state information directory, which is `/lfs/ocre` on Zephyr. So the images have to be in the storage partition. `west flash` alone only writes the application, and then the demo fails.

The first time, flash the file with both, as [merged.hex](../BuildSystemZephyr.md#mergedhex) explains:

```sh
west flash --hex-file build/zephyr/merged.hex
```

After this, `west flash` is enough. The output of the demo is in the console of the board.

### NuttX

Use the [tools for NuttX](../GetStartedNuttx.md#tools), which also build the images. Build it from the root of the repository. This is for the simulator:

```sh
src/samples/demo/nuttx/build.sh sim
```

The script works as the one of the [mini sample](mini.md#nuttx), with the same boards and options. Here too, the sample is a program of the shell, `ocre_demo`, in a firmware without `ocred`. Start the simulator, and run it:

```
$ build/firmware/nuttx
nsh> ocre_demo
```

The images are a part of the firmware. When it starts, it copies them to the flash, in `/data/ocre/images`, if they are not there yet. So there is nothing else to flash.

The sample was run in the simulator and in QEMU. For the two real boards, it was only built.

The program is a NuttX application, in `src/samples/demo/nuttx/apps/examples/ocre_demo`. To use it in [your own system](../GetStartedNuttx.md#add-it-to-your-own-system), copy this directory to `apps/examples`, enable `CONFIG_OCRE_DEMO`, and put the images in the `images` directory of the working directory.

## Customization

On Linux and Zephyr, it is possible to customize the preloaded containers in the demo sample [state information](../StateInformation.md) directory through the following variables.

- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images to be added to the state information directory.
- `OCRE_SDK_PRELOADED_IMAGES`: List of ocre-sdk submodule target images to be added to the state information directory.

Note that for `OCRE_PRELOADED_IMAGES` the path to the container files must be absolute. And `OCRE_SDK_PRELOADED_IMAGES` list targets for the ocre-sdk build that should be added to the state information directory. Both variables can be included. For example, in Linux, we could have done:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=webserver.wasm;filesystem.wasm" "-DOCRE_PRELOADED_IMAGES=/absolute/path/to/image1.wasm;/absolute/path/to/image2.wasm"
```

Note the `"` are required because we have `;` in the lists.

And these containers will be added to the state information directory.

On NuttX, the option `-i` of the script adds an image: the name of one from ocre-sdk, or the path of a file. It can be used several times:

```sh
src/samples/demo/nuttx/build.sh -i webserver -i /absolute/path/to/image1.wasm <board>
```

Also, please note that this will not automatically include the execution of these images in the demo,
so you will probably want to modify the demo application to run the images you have passed.

For more information about build customization, please refer to the [Linux Build System](../BuildSystemLinux.md) or [Zephyr Build System](../BuildSystemZephyr.md) documentation, or to the [script for NuttX](firmware.md#nuttx).
