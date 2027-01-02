<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for NuttX

This page is for those who want to build Ocre for [NuttX](https://nuttx.apache.org). It explains how to install the tools, how to get the sources, how to build and run a sample, and all the [options of the build](#build-options). To try a firmware without a build, use the [firmware of a release](samples/firmware.md#the-firmware-of-a-release).

The same page for the other systems is the one for [Linux](Linux.md) and for [Zephyr](Zephyr.md).

The [overview of the samples](../containers/samples/README.md#firmware-samples) has the ones for NuttX. Each one has a page, which explains how to build and run it. Its files for NuttX are in `src/samples/NAME/nuttx`.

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

The [WASI SDK](Linux.md#wasi-sdk), to compile the programs of containers:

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

You do not have to get NuttX. The builds here [download it](#the-build-script), always in the same version.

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
nsh> ocre run hello-world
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

## Build options

### Kconfig

There are several Kconfig options that can be used to configure Ocre. They are described in the `nuttx/ocre/Kconfig` file in this repository. The ones that start with `CONFIG_OCRE_FIRMWARE` belong to the `firmware` sample, and are in `src/samples/firmware/nuttx/app/Kconfig`.

The easiest way to see them is to first build one of the samples, and then open the menu in the build directory:

```sh
make -C build/nuttx menuconfig
```

[Configuration for NuttX](application/NuttxConfiguration.md) describes the most important ones.

The build script makes the configuration again when one of its files changes, and what was changed in the menu is lost. To keep an option, write it to a file, and give the file to the script with `-c`. If an option is there more than once, the last one is used. This is the order:

1. The configuration of the board in NuttX, which the line `# NuttX configuration: NAME` of the board chooses, or `nsh`
2. `prj.conf`, `webclient.conf` and `ssh.conf`, for all the boards
3. `https.conf` and `remote.conf`, if the file of the board enables the downloads with https
4. The file of the board, in the directory `boards`
5. The files of `-c`
6. The certificates of `-t`, or the [default](samples/firmware.md#https-with-nuttx) for the simulator and QEMU, and what the script of the board adds

If a file of `-c` disables the downloads, https, the remote control or SSH, the script does not use `webclient.conf`, `https.conf`, `remote.conf` or `ssh.conf`, and leaves out the lines of its other files that need this feature. All the lines of your own files stay. If NuttX does not accept one of them, the build fails.

### Build-time variables

They are variables of the environment:

- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `JOBS`: How many files are compiled at the same time. By default, it is the number of processors.

The images and the certificates are not variables, but the options `-i` and `-t` of the script. The option `CONFIG_OCRE_HTTPS_CA_FILES` has the list of [certificates to trust](application/NuttxConfiguration.md#trusted-certificates), also without the script.

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](../contributing/Versioning.md) explains where they come from, and how a program reads them. `ocre version` prints them. They are not related to the version of NuttX.

## Storage

In NuttX, the [state information](../how-it-works/StateInformation.md) is in the directory of `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`, `/data/ocre`. The parent directory `/data` must exist when Ocre starts.

There is no partition that the build could write. NuttX formats the flash the first time that it is mounted, for example with the option `autoformat` of littlefs. The `firmware` sample mounts it, if the board does not do it. [Storage](application/NuttxConfiguration.md#storage) has the options.

So the images that you preload are a part of the program: the script puts the `.tar` files into `images.c`. When the firmware starts, it loads each one, as `ocre load` does, if there is no image with the same name. If this fails, the console shows the reason, and `ocred` still runs.

## The files of the build

The script copies these files to `build/firmware`:

| File | What it is |
|------|------------|
| `nuttx` | The program with its debug information, in the format ELF. For the simulator, this is what you start, and for QEMU, the argument of `-kernel` |
| `.config` | All the options that were used |
| `nuttx.uf2`, `nuttx.hex` | For the Pico Plus 2 W, with USB and with a debug probe |
| `nuttx.bin` | For the ESP32-S3 |
| `LICENCE.cypress`, `LICENSE-espressif.txt` | The licenses of the binary parts for Wi-Fi, for the boards that have them |

There is only one file to flash, and it does not change the storage of the board. The page of [each board](#boards) explains how.

## How the build works

NuttX makes one firmware with everything in it: the system, and all the programs. There is no separate build of the Ocre Library. For another board or another sample, use another build directory. Otherwise, everything is built again.

For more information about the build of NuttX, please refer to the [NuttX documentation](https://nuttx.apache.org/docs/latest/quickstart/index.html).

### The build script

`src/samples/firmware/nuttx/build.sh` is the shortest way to a firmware with Ocre. It has its own copy of NuttX in the build directory, so it does not need another one. This is what it does:

1. It downloads the two repositories of NuttX, always at the commits that are at the top of the script: [nuttx](https://github.com/apache/nuttx) at `f9ce00c3ef591ce397af4d27e1663da659c3ebb3`, and [nuttx-apps](https://github.com/apache/nuttx-apps) at `60f23844dd763f4d5507932cc2f21899a03d0789`.
2. It applies our [changes in NuttX](../contributing/ChangesInNuttx.md).
3. It adds the Ocre application, and the program of the sample, as symbolic links to this repository. NuttX writes the objects next to them, so nothing is written to the repository.
4. It builds the examples of `ocre-sdk` that you have chosen, makes images of them with [`ocre-image`](../containers/BuildingImages.md#with-ocre-image), and puts them in the firmware.
5. It makes the [configuration](#kconfig), and fails if NuttX does not accept one of the options.
6. It runs `make`, and copies the [result](#the-files-of-the-build) to the directory `firmware`.

The next time, only what changed is built again.

The scripts of the `mini` and `demo` samples call this one, with the option `-a` for their program. The system tests do it too, with `tests/system/nuttx/build.sh`. The [firmware](samples/firmware.md#build-it-for-nuttx) page has all the options of the script.

A board can have a script in `src/samples/firmware/nuttx/boards`, for what NuttX does not do. [Add a NuttX board](boards/AddNuttxBoard.md#board-specific-configuration) explains it.

### The NuttX application

Ocre is an application for NuttX, in the directory `nuttx/ocre` of this repository. Its place in the NuttX applications is `apps/system/ocre`. It has these files:

| File | What it does |
|------|--------------|
| `Kconfig` | The [options](#kconfig). They are in the menu of NuttX, in "Application Configuration", "System Libraries and NSH Add-Ons" |
| `Makefile` | Builds the Ocre Library with the runtime engine, and the programs [`ocred` and `ocre`](../using/modes/monolithic.md#on-nuttx), and the [client library](application/ClientLibrary.md) |
| `Make.defs` | Adds the application to the build. It also gives the directories with the public headers to all the other applications, so they can include `<ocre/ocre.h>` and `<ocre/vfs.h>` |

There is nothing else to link: in NuttX, all the applications are in one library. An application of your own only includes the header, and calls the functions.

**The sources.** The application itself has no source code of Ocre. It looks for it in its subdirectory `ocre`:

- If this has a `.git`, the sources are used as they are. This is the case for our script, and for a clone of this repository.
- Otherwise, `make` downloads the commit or tag of `CONFIG_SYSTEM_OCRE_VERSION`, which is the tag of the release in the sources of a release, and `main` in the others, and the runtime engine in the commit of `CONFIG_SYSTEM_OCRE_WAMR_VERSION`.

**The runtime engine.** The archives of GitHub do not have the submodules, so the version of the runtime engine is written twice: as the submodule `wasm-micro-runtime`, and as the default of `CONFIG_SYSTEM_OCRE_WAMR_VERSION`. Both must be the same. If you change the submodule, also change the default in `nuttx/ocre/Kconfig`. The build script compares them, and stops if they are different.

The makefile of the runtime engine for NuttX is written for the package of the NuttX applications. So the Makefile of Ocre sets the options of that package (`CONFIG_INTERPRETERS_WAMR_...`) itself, with the values that the containers need. This is why both cannot be in one firmware.

**The files for POSIX.** Most of the code in `src/platform/posix` is also used on NuttX. The Makefile has the list of files, so add a new one there. [Platform](../how-it-works/Platform.md#nuttx) explains the ones that are different.

### The samples

The samples use the Ocre application, and can be used for demonstration or as a starting point for your own system. Each program is an application too:

| Sample | Program | Script |
|--------|---------|--------|
| [mini](samples/mini.md) | `src/samples/mini/nuttx/apps/examples/ocre_mini` | `src/samples/mini/nuttx/build.sh` |
| [demo](samples/demo.md) | `src/samples/demo/nuttx/apps/examples/ocre_demo` | `src/samples/demo/nuttx/build.sh` |
| [firmware](samples/firmware.md) | `src/samples/firmware/nuttx/app` | `src/samples/firmware/nuttx/build.sh` |

## Your own application

To run containers from your own program, or to add the `ocre` command to your own NuttX system, check [NuttX application](application/CustomNuttxApplication.md).
