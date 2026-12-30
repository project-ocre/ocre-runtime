<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr build system

This page is for those who change Ocre, or who add it to their own Zephyr project. It describes how Ocre is built with the build system of Zephyr, and the options of this build. For the first steps, check [Building for Zephyr](../building/Zephyr.md). The same page for the other systems is the one for [Linux](BuildSystemLinux.md) and for [NuttX](BuildSystemNuttx.md).

Since Zephyr does not support multiple applications, we need to build each sample separately. For this reason, we recommend the usage of multiple `build` directories with west.

For more information about west and Zephyr, please refer to the [Zephyr documentation](https://docs.zephyrproject.org/latest/guides/west/index.html).

## Build integration

We provide several points of integration with Zephyr:

- Ocre West Project
- Ocre Zephyr Module
- Ocre Sample Applications
  - mini
  - demo
  - firmware

The general usage of these points of integration are described below.

### West project

The Ocre West Project is a lightweight way of getting started with Ocre development.
It should just check out the very few modules and tools necessary for Ocre development on a supported board.

It is defined by the `west.yml` file in the root directory of the project.

There are two main possibilities to use it. If the Ocre runtime source code is already checked out, you can use the following command to initialize the project (run from the root of the source tree):

```sh
west init -l .
```

Here, `-l .` tells west to initialize the project using the manifest (`west.yml` in the current directory).

This will create a `.west` directory in `..` (i.e. side by side with the ocre-runtime directory). And when `west update` is run, Zephyr and its modules will also be checked out in `..`.

This is the recommended way to work with the [Devcontainers](../building/Devcontainers.md).

If the Ocre runtime source code is not checked out, you use a remote path to check out the Ocre West Project:

```sh
west init -m https://github.com/project-ocre/ocre-runtime.git
```

This will create a `.west` directory in the current directory, and when `west update` is run, Ocre, Zephyr and its modules will be checked out in the current directory.

With this project initialized, the following command is to actually check out all the code:

```sh
west update
```

This does not check out the submodules of Ocre. If they are missing, run this in the ocre-runtime directory:

```sh
git submodule update --init --recursive
```

And then you can proceed to building one of the sample applications below.

### Changes in Zephyr

`west.yml` does not use the release 4.5.1 of Zephyr directly, but the branch [`ocre-v4.5.1`](https://github.com/project-ocre/zephyr/tree/ocre-v4.5.1) of our copy. It is this release with some corrections, most of them for the network, and two pull requests for the [Pico Plus 2 W](../building/boards/zephyr/pico_plus2_w.md):

| Pull request | For | State |
|--------------|-----|-------|
| [130558](https://github.com/zephyrproject-rtos/zephyr/pull/130558) | The external RAM | In Zephyr after 4.5.1 |
| [130575](https://github.com/zephyrproject-rtos/zephyr/pull/130575) | The board | Not in Zephyr yet |
| [127967](https://github.com/zephyrproject-rtos/zephyr/pull/127967) | IPv6. Without it, the packets for a host that does not answer take all the buffers for sending | In Zephyr after 4.5.1 |
| Not proposed yet | The end of a TCP connection, if the other side has not acknowledged all the data. Without it, a container can wait for the end until the connection times out, and then gets an error | Not in Zephyr yet |
| Not proposed yet | `poll()` and the end of a connection. Without it, a program can wait forever if the connection ends just before `poll()` begins to wait | Not in Zephyr yet |
| Not proposed yet | UDP sockets that a program does not read. Without it, the packets for them take all the network buffers, and then nothing else can use the network. This adds the option `CONFIG_NET_SOCKETS_DGRAM_RX_SHARE` | Not in Zephyr yet |
| Not proposed yet, but reported in [130828](https://github.com/zephyrproject-rtos/zephyr/issues/130828) | The network of QEMU with `mps2/an521`. Without it, the largest packets never arrive, and for example a login with SSH hangs. This happens with many receive buffers, such as the 64 of our firmware | Not in Zephyr yet |
| Not proposed yet | The network of QEMU with `mps2/an521`, after there was no buffer for a packet. Without it, nothing arrives anymore, for example during a download with https | Not in Zephyr yet |
| Not proposed yet | The time of `pthread_cond_timedwait()` and similar functions. Without it, they can end up to 1 ms too early. In `native_sim`, a container that uses a timer can then stop the whole program | Not in Zephyr yet |
| Not proposed yet | Sending without waiting. Without it, a send with `O_NONBLOCK` waits up to one second if there is no free network buffer | Not in Zephyr yet |
| Not proposed yet | Busy threads on Cortex-M. Without it, a busy thread can keep the others with the same priority from running, for example the other threads of its container. This happens if the clock interrupts a thread that begins to wait | Not in Zephyr yet |

If you use Ocre in [your own workspace](../building/application/CustomZephyrApplication.md), you need the corrections if your containers use the network or more than one thread, and the pull requests for the Pico Plus 2 W. Without them, Zephyr says that it does not find the board. Use the same branch, or a version of Zephyr that has all of them.

When there is a release with all of them, `west.yml` goes back to it.

### Zephyr module

Ocre is provided as a Zephyr module. This makes it easy to integrate with existing Zephyr projects.

The module is defined by the `zephyr` directory in the root of the project. This adds some configuration variables
and kconfig options to Zephyr. Ocre is also built as a library, as it does not implement the function `main()`.
The user is free to implement it on their own projects.

The module is usually included in a Zephyr project through the use of the `ZEPHYR_EXTRA_MODULES` CMake variable or the `EXTRA_ZEPHYR_MODULES` environment variable.

The samples described below already do this, so no extra configuration is required.

### Sample applications

The provided sample applications use the Ocre Zephyr Module and can be used for demonstration
or a starting point for your own projects.

These applications already include the Zephyr module on their `CMakeLists.txt` file, by setting the variable `ZEPHYR_EXTRA_MODULES`.

## Configuration

This section describes the build-time configuration required for Ocre to work.

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](Versioning.md) explains where they come from, and how a program reads them. They are not related to the version of Zephyr, or to the `VERSION` file of a Zephyr application.

### Kconfig

There are several Kconfig options that can be used to configure Ocre.
They are described in the `zephyr/Kconfig` file in this repository.

The easiest way to configure them is to first build one of the Ocre sample applications, and then do:

```sh
west build -t menuconfig
```

Then navigate to Modules -> ocre and look for their help pages. [Configuration for Zephyr](../building/application/ZephyrConfiguration.md) describes the most important ones.

The Kconfig system is also used to extract the variables `CONFIG_OCRE_STORAGE_PARTITION_ADDR`, `CONFIG_OCRE_STORAGE_PARTITION_SIZE` and `CONFIG_OCRE_STORAGE_PARTITION_BLOCK_SIZE`. These parameters are used to generate the littlefs storage partition `merged.hex` file described below.

### build-time variables

Some relevant build-time variables are described below:

- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images (`.tar`) to be added to the state information directory. [`ocre-image`](../containers/BuildingImages.md#convert-a-compiled-wasm-file) makes them. A `.wasm` file is an error.
- `OCRE_SDK_PRELOADED_IMAGES`: List of examples of the ocre-sdk submodule, such as `hello-world`. The build makes an image of each one, with the same name, and adds it to the state information directory.
- `OCRE_HTTPS_CA_FILES`: List of absolute paths of the [certificates to trust](../building/application/ZephyrConfiguration.md#trusted-certificates) for downloads with https. For `native_sim` and QEMU, the `firmware` sample has a [default](../building/samples/firmware.md#https-with-zephyr).
- `OCRE_TRUST_FILES`: List of absolute paths of the public keys that [sign the images](../building/application/ZephyrConfiguration.md#images).

### Storage partition

In Zephyr, the [state information](../how-it-works/StateInformation.md) is usually stored in a separate littlefs flash partition,
defined in the device tree. We use the widely used `storage_partition` device-tree labelled partition mounted at
`/lfs`. This is usually done with a `fstab.overlay` file (already included in our samples).

Ocre will use a directory `ocre` inside this filesystem. For more information, see [StateInformation.md](../how-it-works/StateInformation.md).

The `fstab.overlay` file is included by appending to the list `EXTRA_DTC_OVERLAY_FILE` in the samples `CMakeLists.txt` files.

### merged.hex

With `CONFIG_OCRE_MERGE_HEX=y`, the build makes the file `merged.hex`. It has the Zephyr application and the storage partition, with the [state information](../how-it-works/StateInformation.md) and the preloaded images.

This option is off by default. The demo and firmware samples enable it for `b_u585i_iot02a` and `esp32s3_devkitc`, but not for `pico_plus2/rp2350b/m33_0/w`. For this one, and for other boards, add `-DCONFIG_OCRE_MERGE_HEX=y` after `--` in the command `west build`. On the chips of Espressif, this is only possible with `CONFIG_ESP_SIMPLE_BOOT`, which is the default without MCUboot. It uses the storage partition variables described above, which are usually detected automatically.

`west flash` alone only writes the application. So the first time, flash `merged.hex`, which also writes the images:

```sh
west flash --hex-file build/zephyr/merged.hex
```

For the chips of Espressif, the file is `merged.bin`, because `esptool` cannot use `zephyr.hex`:

```sh
west flash --bin-file build/zephyr/merged.bin
```

- The option `--hex-file` can be different for the runner of your board, which is the program that flashes it.
- This can take a long time, because of the size. For the next times, `west flash` is enough: it does not erase the storage partition.
- If the build cannot make `merged.hex` for your board, build again without this option, and flash only the application. This is also the way if its runner cannot flash the file. Then get the images with `ocre pull` or `ocre load`, in the [firmware](../building/samples/firmware.md) sample.
