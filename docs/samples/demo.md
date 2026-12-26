<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# demo sample

The demo sample will run a few scenarios in a sequential demonstration. It is for Linux and Zephyr. Read it, in `src/samples/demo/main.c`, to learn how to give capabilities and volumes to containers, and how to kill them and wait for them.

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

This sample will load the container images from the state information directory,
which in Zephyr is `/lfs/ocre` by default. This directory should have an `images`
subdirectory preloaded with the required images.

If we just use `west flash` here, it will flash the main app partition, but if the
images are not in the filesystem, the demo will fail.

As part of the build artifacts, on supported platforms, is `merged.hex` which is
a hex file providing the application and the storage_partition with the state information data with the required preloaded images for the demo.

To flash this hex, use a command like:

```sh
west flash --hex-file build/zephyr/merged.hex
```

For the `esp32s3_devkitc`, the file is `merged.bin`:

```sh
west flash --bin-file build/zephyr/merged.bin
```

Note that the `--hex-file` option might be different depending on your runner,
and the `merged.hex` file might not have been built for your board because of
missing configuration.
Check the [Zephyr build system](../BuildSystemZephyr.md) document for more information.

Depending on the size, it might take a long time to flash it.
For this reason we recommend doing this the first time, so it will preload the images,
and for subsequent development and flashing of Ocre, we can then just do:

```sh
west flash
```

which should not erase the storage partition.

If you monitor the UART or console from your Zephyr board, you should get the execution output.

If it is not possible to flash the storage_partition with west, as a workaround,
it is possible to use the [firmware](firmware.md) sample with `ocre pull` to populate the images
directory, and then flash just this demo with `west flash`.

## Customization

It is possible to customize the preloaded containers in the demo sample [state information](../StateInformation.md) directory through the following variables.

- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images to be added to the state information directory.
- `OCRE_SDK_PRELOADED_IMAGES`: List of ocre-sdk submodule target images to be added to the state information directory.

Note that for `OCRE_PRELOADED_IMAGES` the path to the container files must be absolute. And `OCRE_SDK_PRELOADED_IMAGES` list targets for the ocre-sdk build that should be added to the state information directory. Both variables can be included. For example, in Linux, we could have done:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=webserver.wasm;filesystem.wasm" "-DOCRE_PRELOADED_IMAGES=/absolute/path/to/image1.wasm;/absolute/path/to/image2.wasm"
```

Note the `"` are required because we have `;` in the lists.

And these containers will be added to the state information directory.

Also, please note that this will not automatically include the execution of these images in the demo,
so you will probably want to modify the demo application to run the images you have passed.

For more information about build customization, please refer to the [Linux Build System](../BuildSystemLinux.md) or [Zephyr Build System](../BuildSystemZephyr.md) documentation.
