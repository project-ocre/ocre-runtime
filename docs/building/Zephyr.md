<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for Zephyr

This page is for those who want to build Ocre for [Zephyr](https://zephyrproject.org). It explains how to install the tools, how to get Zephyr, and how to build and run a sample. To try a firmware without a build, use the [firmware of a release](samples/firmware.md#the-firmware-of-a-release).

The same page for the other systems is the one for [Linux](Linux.md) and for [NuttX](Nuttx.md).

The samples we currently provide for Zephyr are the following. Check their specific instruction for
detailed explanation for each sample:

- [`src/samples/mini/zephyr`](samples/mini.md)
- [`src/samples/demo/zephyr`](samples/demo.md)
- [`src/samples/firmware/zephyr`](samples/firmware.md)

Refer to the [Zephyr build system](../contributing/BuildSystemZephyr.md) documentation for more information.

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

The [WASI SDK](https://github.com/WebAssembly/wasi-sdk/releases), to build containers:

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

The Zephyr build can be done in two ways. We provide a west project with the minimal amount of Zephyr modules,
targeting our standard boards; and a more traditional Zephyr-centric development, where the whole Zephyr modules and toolchains are installed. These options are described below.

### West project

Use this if you are developing for Ocre and do not care too much about Zephyr development or adding new boards.
The Ocre West project is minimalistic and focuses on a few boards, and includes only the necessary Zephyr
modules. If you are looking for developing Zephyr or other custom applications, modules, or boards, you should
set up a standard Zephyr West project, described below.

Zephyr and its modules will be checked out alongside the ocre-runtime repository. In the devcontainer, this is
`/workspaces/zephyr`, `/workspaces/modules` and so on. In the host, we recommend ocre-runtime to be checked-out in a subdirectory of a workspace, for example:

```sh
mkdir -p ~/zephyrproject
cd ~/zephyrproject
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
```

If you open the repository in devcontainer, you have already cloned the repository and can continue with the instructions.

If you need, make sure you have all the submodules checked out:

```sh
git submodule update --init --recursive
```

Initialize Zephyr build using Ocre West Project Manifest. From the ocre repository root:

```sh
west init -l .
west update
```

If you do not use the devcontainer, now install the Python packages and the toolchains, as described in [Tools for Ubuntu](#tools-for-ubuntu). Then [build a sample](#build-and-run).

### Zephyr module

Use this if you need to add new boards, or need to extensively change the Zephyr build configuration.
This is the standard recommended point of integration with Zephyr. All the modules and boards support
will be checked out.

The base instructions are based on [Getting Started Guide](https://docs.zephyrproject.org/latest/getting_started/index.html).

```sh
mkdir -p ~/zephyrproject
cd ~/zephyrproject
west init --mr v4.5.1
west update
```

Now, clone Ocre runtime:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
```

For the Pico Plus 2 W, Zephyr also needs [some changes](../contributing/BuildSystemZephyr.md#changes-in-zephyr).

Now install the Python packages and the toolchains, as described in [Tools for Ubuntu](#tools-for-ubuntu). Then [build a sample](#build-and-run).

## Build and run

Build a sample. This is the [firmware](samples/firmware.md#build-it-for-zephyr) sample for the simulator, with an image. The command is for the directory of the workspace, which is the parent of the `ocre-runtime` directory. So from the root of the repository, do `cd ..` first:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DOCRE_SDK_PRELOADED_IMAGES=hello-world
```

Make sure you are in a directory inside the Zephyr workspace and the path to the Ocre sample is correct. The other pages run `west build` from the root of the repository, so there the path is only `src/samples/firmware/zephyr`.
This will create a `build` directory in the current directory. It is possible to use multiple different build
directories for each sample, just by switching to a different directory.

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

## Your own application

To run containers from your own Zephyr application, check [Zephyr application](application/CustomZephyrApplication.md).
