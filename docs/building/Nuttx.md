<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for NuttX

This page is for those who want to build Ocre for [NuttX](https://nuttx.apache.org). It explains how to install the tools, how to get the sources, and how to build and run a sample. To try a firmware without a build, use the [firmware of a release](samples/firmware.md#the-firmware-of-a-release).

The same page for the other systems is the one for [Linux](Linux.md) and for [Zephyr](Zephyr.md).

The samples we currently provide for NuttX are the following. Check their specific instruction for
detailed explanation for each sample:

- [`src/samples/mini/nuttx`](samples/mini.md)
- [`src/samples/demo/nuttx`](samples/demo.md)
- [`src/samples/firmware/nuttx`](samples/firmware.md)

Refer to the [NuttX build system](../contributing/BuildSystemNuttx.md) documentation for more information.

## Tools

### Devcontainer

The `nuttx` [devcontainer](Devcontainers.md) has all of them. Without it, install them as in the next section.

**On macOS, the build directory must be inside of the container,** such as `/tmp/ocre`. NuttX writes to one library from many processes, and in a directory that Docker shares with macOS, the library is damaged. The build then ends with `undefined reference` for all the programs. The build directory is the last argument of the script. Copy the firmware from there to the shared directory, to flash it.

### Tools for Ubuntu

If you do not use the Devcontainer, install these tools on a computer with Linux. This is for Ubuntu 24.04:

```sh
sudo apt update
sudo apt install --no-install-recommends bison build-essential ca-certificates cmake curl flex \
  git gperf kconfig-frontends-nox libelf-dev openssh-client openssl python3 python3-venv unzip xz-utils xxd
```

The [WASI SDK](Linux.md#wasi-sdk), to build containers:

```sh
sudo mkdir -p /opt/wasi-sdk && \
    curl -sSL https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-29/wasi-sdk-29.0-$(uname -m | sed s/aarch64/arm64/)-linux.tar.gz | \
        sudo tar zxvf - --strip-components=1 -C /opt/wasi-sdk
```

This is enough for the simulator. For the Pico Plus 2 W and QEMU, also install the compiler for Arm, and QEMU itself:

```sh
sudo apt install --no-install-recommends gcc-arm-none-eabi libnewlib-arm-none-eabi qemu-system-arm
```

The QEMU of Ubuntu 24.04 is [too old](boards/nuttx/qemu.md#build) for the firmware with NuttX. The Devcontainer builds a newer one.

For the ESP32-S3, install the compiler of Espressif, and `esptool`, which creates the file for the flash:

```sh
sudo mkdir -p /opt/xtensa-esp-elf && \
    curl -sSL https://github.com/espressif/crosstool-NG/releases/download/esp-14.2.0_20241119/xtensa-esp-elf-14.2.0_20241119-$(uname -m)-linux-gnu.tar.xz | \
        sudo tar xJf - --strip-components=1 -C /opt/xtensa-esp-elf
python3 -m venv ~/esptool-venv
~/esptool-venv/bin/pip install esptool==5.3.1
```

Both have to be in the `PATH` of the shell where you build:

```sh
export PATH="$PATH:/opt/xtensa-esp-elf/bin:$HOME/esptool-venv/bin"
```

These are the same tools as in the Devcontainer, in `.devcontainer/nuttx/Dockerfile`.

## Get the sources

Get the repository, with its submodules, and go to its root:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
```

If you already have it, but without the submodules, get them with:

```sh
git submodule update --init --recursive
```

You do not have to get NuttX. The builds here [download it](../contributing/BuildSystemNuttx.md#build-script), always in the same version.

## Build and run

Build a sample, from the root of the repository. This is the [firmware](samples/firmware.md#build-it-for-nuttx) sample for the simulator, with an image:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world sim
```

This will create a `build` directory in the current directory. It is possible to use a different one for each board or sample: add it at the end of the command. The first build takes longer, because it downloads NuttX.

You can replace `sim` with any other [supported board](#boards), and `src/samples/firmware/nuttx` with the directory of any other sample.

For the simulator, run the sample as:

```sh
build/firmware/nuttx
```

This is the shell of NuttX, with the `ocre` command:

```
nsh> ocre run hello-world.wasm
nsh> ocre ps
```

`poweroff` ends the simulator.

For a physical target, you need to flash the firmware to the board. The images are a part of it. The page of each board explains how, and how to connect to its console.

[Monolithic](../using/modes/monolithic.md#differences-to-the-daemon) explains what is different from Linux.

## Boards

Please refer to the board specific instructions for more details:

| Board | Name in NuttX |
|-------|---------------|
| [Simulator (sim)](boards/nuttx/simulator.md) | `sim` |
| [QEMU](boards/nuttx/qemu.md) | `qemu-armv7a` |
| [Espressif ESP32-S3-DevKitC-1](boards/nuttx/esp32s3_devkitc.md) | `esp32s3-devkit` |
| [Pimoroni Pico Plus 2 W](boards/nuttx/pico_plus2_w.md) | `pimoroni-pico-plus-2-w` |

The three samples can be built for all of them. For another board of NuttX, check [Add a NuttX board](boards/AddNuttxBoard.md).

## Your own application

To run containers from your own program, or to add the `ocre` command to your own NuttX system, check [Custom NuttX Application](application/CustomNuttxApplication.md).
