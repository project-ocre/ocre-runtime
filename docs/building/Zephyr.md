<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for Zephyr

This page is for those who want to build Ocre for [Zephyr](https://zephyrproject.org). It explains how to install the tools, how to get Zephyr, how to build and run a sample, and all the [options of the build](#build-options). To try a firmware without a build, use the [firmware of a release](samples/firmware.md#the-firmware-of-a-release).

The same page for the other systems is the one for [Linux](Linux.md) and for [NuttX](Nuttx.md).

The [overview of the samples](../containers/samples/README.md#firmware-samples) has the ones for Zephyr. Each one has a page, which explains how to build and run it. Its files for Zephyr are in `src/samples/NAME/zephyr`.

## Tools

### Devcontainer

The `zephyr` [devcontainer](Devcontainers.md) has all of them. Without it, install them as in the next section.

### Tools for Ubuntu

If you do not use the Devcontainer, install these tools. For other systems, check the [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) of Zephyr.

```sh
sudo apt update
sudo apt install --no-install-recommends git cmake ninja-build gperf \
  ccache dfu-util device-tree-compiler wget python3-dev python3-venv python3-tk \
  xz-utils file make gcc libsdl2-dev libmagic1 curl
```

The [32-bit variant of the simulator](boards/zephyr/simulator.md#32-bit-variant) needs one package more.

The [WASI SDK](https://github.com/WebAssembly/wasi-sdk/releases), to compile the programs of containers:

```sh
sudo mkdir -p /opt/wasi-sdk && \
    curl -sSL https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-29/wasi-sdk-29.0-$(uname -m | sed s/aarch64/arm64/)-linux.tar.gz | \
        sudo tar zxvf - --strip-components=1 -C /opt/wasi-sdk
```

The [Building for Linux](Linux.md#wasi-sdk) page has more about it.

West, and a Python package that Ocre needs to create the file system with the images. They are in a virtual environment, so the Python packages of the system stay as they are:

```sh
mkdir ~/zephyrproject
python3 -m venv ~/zephyrproject/.venv
source ~/zephyrproject/.venv/bin/activate
pip install west littlefs-python
```

The next step is to get Zephyr, with one of the two options [below](#get-the-sources). After `west update` there, come back here, and install the Python packages and the toolchains of Zephyr:

```sh
west zephyr-export
west packages pip --install
west sdk install -t x86_64-zephyr-elf aarch64-zephyr-elf arm-zephyr-eabi
```

For the ESP32-S3, also install `xtensa-espressif_esp32s3_zephyr-elf`.

## Get the sources

There are two ways to get Zephyr:

- The [west project](#west-project) of Ocre has only what Ocre and its boards need. Use it to build a sample, or to change Ocre.
- The [complete Zephyr](#zephyr-module), with Ocre as a module. Use it for other boards, and for your own applications and modules.

### West project

Zephyr and its modules will be next to the `ocre-runtime` directory. So put it into a directory of its own, the workspace:

```sh
mkdir -p ~/zephyrproject
cd ~/zephyrproject
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
```

If you already have it, but without the submodules, get them with `git submodule update --init --recursive`. In the devcontainer, it is already there, and the workspace is `/workspaces`.

Now get Zephyr, from the root of the repository:

```sh
west init -l .
west update
```

If you do not use the devcontainer, now install the Python packages and the toolchains, as described in [Tools for Ubuntu](#tools-for-ubuntu). Then [build a sample](#build-and-run).

### Zephyr module

This is the usual way to work with Zephyr, as in its [Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). It gets all the modules, and the support for all the boards:

```sh
mkdir -p ~/zephyrproject
cd ~/zephyrproject
west init -m https://github.com/project-ocre/zephyr --mr ocre-v4.5.1
west update
```

This is Zephyr 4.5.1 with [our changes](../contributing/ChangesInZephyr.md). Without them, the `firmware` sample and the Pico Plus 2 W cannot be built, and the errors of the list can happen with the others.

The Pico Plus 2 W also needs the project `cyw43-driver`, which is only in the west project of Ocre. [Add it to your workspace](boards/zephyr/pico_plus2_w.md#your-own-application).

Then get Ocre:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
```

Now install the Python packages and the toolchains, as described in [Tools for Ubuntu](#tools-for-ubuntu). Then [build a sample](#build-and-run).

## Build and run

Build a sample. This is the [firmware](samples/firmware.md#build-it-for-zephyr) sample for the simulator, with an image. The command is for the directory of the workspace, which is the parent of the `ocre-runtime` directory. So from the root of the repository, do `cd ..` first:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf -DOCRE_SDK_PRELOADED_IMAGES=hello-world
```

`-DEXTRA_CONF_FILE=boards/overlay-nsos.conf` is only for the simulator, which uses [the network of your computer](boards/zephyr/simulator.md#network) with it. Leave it out for a board.

Make sure you are in a directory inside the Zephyr workspace and the path to the Ocre sample is correct. The other pages run `west build` from the root of the repository, so there the path is only `src/samples/firmware/zephyr`.
This creates the directory `build` in the current directory. [Another sample or board](#how-the-build-works) needs another one.

You can replace `native_sim/native/64` with any other [supported board](#boards), and `src/samples/firmware/zephyr` with the directory of any other sample.

For the simulator, run the sample as:

```sh
west build -t run
```

This is the shell of Zephyr, with the `ocre` command:

```
ocre:~$ ocre run hello-world
ocre:~$ ocre ps
```

Ctrl-C ends the simulator.

For a physical target, you need to flash the image to the board:

```sh
west flash
```

This does not write the preloaded images. The page of each sample and of each board explains how to flash them too, for example [Flashing](samples/firmware.md#flash-it-with-zephyr) for the `firmware` sample. The page of the board also explains how to connect to its console.

[Monolithic](../using/modes/monolithic.md#differences-to-the-daemon) explains what is different from Linux.

## Boards

Please refer to the board specific instructions for more details:

| Board | Name in Zephyr |
|-------|----------------|
| [Simulator (native_sim)](boards/zephyr/simulator.md) | `native_sim/native/64`, `native_sim` |
| [QEMU](boards/zephyr/qemu.md) | `mps2/an521/cpu0` |
| [Espressif ESP32-S3-DevKitC-1](boards/zephyr/esp32s3_devkitc.md) | `esp32s3_devkitc/esp32s3/procpu` |
| [Pimoroni Pico Plus 2 W](boards/zephyr/pico_plus2_w.md) | `pico_plus2/rp2350b/m33_0/w` |
| [ST B-U585I-IOT02A](boards/zephyr/b_u585i_iot02a.md) | `b_u585i_iot02a` |

The three samples can be built for all of them, except for `mps2/an521/cpu0`, which only the `firmware` sample and the tests use. For another board of Zephyr, check [Add a Zephyr board](boards/AddZephyrBoard.md).

## Build options

### Kconfig

The options of Ocre are in the file `zephyr/Kconfig` of this repository.

The easiest way to see and change them is to first build one of the samples, and then open the menu:

```sh
west build -t menuconfig
```

They are in "Modules", "ocre", and each one has a help text. [Configuration for Zephyr](application/ZephyrConfiguration.md) describes the most important ones.

The build reads the place and the size of the [storage partition](#storage-partition) from the device tree, and writes them into `CONFIG_OCRE_STORAGE_PARTITION_ADDR`, `CONFIG_OCRE_STORAGE_PARTITION_SIZE` and `CONFIG_OCRE_STORAGE_PARTITION_BLOCK_SIZE`. [`merged.hex`](#mergedhex) uses them.

### Build-time variables

Give them to `west build` after `--`, with `-D`:

- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images (`.tar`) to be added to the state information directory. [`ocre-image`](../containers/BuildingImages.md#convert-a-compiled-wasm-file) makes them. A `.wasm` file is an error.
- `OCRE_SDK_PRELOADED_IMAGES`: List of examples of the ocre-sdk submodule, such as `hello-world`. The build makes an image of each one, with the same name, and adds it to the state information directory.
- `OCRE_HTTPS_CA_FILES`: List of absolute paths of the [certificates to trust](application/ZephyrConfiguration.md#trusted-certificates) for downloads with https. For `native_sim` and QEMU, the `firmware` sample has a [default](samples/firmware.md#https-with-zephyr).
- `OCRE_TRUST_FILES`: List of absolute paths of the public keys that [sign the images](application/ZephyrConfiguration.md#images).

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](../contributing/Versioning.md) explains where they come from, and how a program reads them. They are not related to the version of Zephyr, or to the `VERSION` file of a Zephyr application.

## Storage partition

The [state information](../how-it-works/StateInformation.md) is in the directory `ocre` of a partition of the flash, with the file system littlefs. The partition is the one with the label `storage_partition` in the device tree.

The samples mount it at `/lfs`, with the file `fstab.overlay`, which their `CMakeLists.txt` adds to the list `EXTRA_DTC_OVERLAY_FILE`.

## merged.hex

With `CONFIG_OCRE_MERGE_HEX=y`, the build makes the file `merged.hex`. It has the Zephyr application and the storage partition, with the [state information](../how-it-works/StateInformation.md) and the preloaded images.

This option is off by default. The demo and firmware samples enable it for `b_u585i_iot02a` and `esp32s3_devkitc`, but not for `pico_plus2/rp2350b/m33_0/w`. For this one, and for other boards, add `-DCONFIG_OCRE_MERGE_HEX=y` after `--` in the command `west build`. On the chips of Espressif, this is only possible with `CONFIG_ESP_SIMPLE_BOOT`, which is the default without MCUboot. It uses the [place and the size](#kconfig) of the storage partition.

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
- If the build cannot make `merged.hex` for your board, build again with `-DCONFIG_OCRE_MERGE_HEX=n`, and flash only the application. This is also the way if its runner cannot flash the file. Then get the images with `ocre pull` or `ocre load`, in the [firmware](samples/firmware.md) sample.

## How the build works

Zephyr makes one firmware with one application. So each sample is a build of its own. Use another `build` directory for each one, and for each board, with the option `-d` of `west build`. Otherwise, `west build` stops with an error. With `-p always`, it builds everything again.

For more information about west and Zephyr, please refer to the [Zephyr documentation](https://docs.zephyrproject.org/latest/develop/west/index.html).

### The west project

The file `west.yml` in the root of the repository is its manifest: the version of Zephyr, with our [changes](../contributing/ChangesInZephyr.md), and the few modules that Ocre needs.

`west init -l .` uses the manifest that is in the current directory. It creates the directory `.west` in the parent directory, and `west update` puts Zephyr and the modules there too.

Without the sources of Ocre, west can get them as well. Then everything is in the current directory:

```sh
west init -m https://github.com/project-ocre/ocre-runtime.git
west update
```

This does not get the submodules of Ocre. Do it in the `ocre-runtime` directory, with `git submodule update --init --recursive`.

### The module

Ocre is a module of Zephyr, in the directory `zephyr` of this repository. It adds the [options](#kconfig) and the Ocre Library to the build. It has no `main()`, because this belongs to your application.

An application gets the module with the CMake variable `ZEPHYR_EXTRA_MODULES`, or with the environment variable `EXTRA_ZEPHYR_MODULES`. The samples set it in their `CMakeLists.txt`, so you can use them as a starting point.

## Your own application

To run containers from your own Zephyr application, check [Zephyr application](application/CustomZephyrApplication.md).
