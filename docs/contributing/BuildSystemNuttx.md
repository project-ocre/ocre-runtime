<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# NuttX build system

This page is for those who change Ocre, or who add it to their own NuttX system. It describes how Ocre is built with the build system of NuttX, and the options of this build. For the first steps, check [Building for NuttX](../building/Nuttx.md). The same page for the other systems is the one for [Linux](BuildSystemLinux.md) and for [Zephyr](BuildSystemZephyr.md).

NuttX makes one firmware with everything in it: the system, and all the programs. There is no separate build of the Ocre Library. For another board or another sample, use another build directory. Otherwise, everything is built again.

For more information about the build of NuttX, please refer to the [NuttX documentation](https://nuttx.apache.org/docs/latest/quickstart/index.html).

## Build integration

We provide several points of integration with NuttX:

- The build script, which gets NuttX and builds one of our samples
- The Ocre application for NuttX, which is a directory for the NuttX applications
- Ocre Sample Applications
  - mini
  - demo
  - firmware

### Build script

`src/samples/firmware/nuttx/build.sh` is the shortest way to a firmware with Ocre. It has its own copy of NuttX in the build directory, so it does not need another one. This is what it does:

1. It downloads the two repositories of NuttX, always at the commits that are at the top of the script: [nuttx](https://github.com/apache/nuttx) at `f9ce00c3ef591ce397af4d27e1663da659c3ebb3`, and [nuttx-apps](https://github.com/apache/nuttx-apps) at `60f23844dd763f4d5507932cc2f21899a03d0789`.
2. It applies our [changes in NuttX](#changes-in-nuttx).
3. It adds the Ocre application, and the program of the sample, as symbolic links to this repository. NuttX writes the objects next to them, so nothing is written to the repository.
4. It builds the examples of `ocre-sdk` that you have chosen, makes images of them with [`ocre-image`](../containers/BuildingImages.md#with-ocre-image), and puts them in the firmware.
5. It makes the [configuration](#kconfig), and fails if NuttX does not accept one of the options.
6. It runs `make`, and copies the [result](#the-files-of-the-build) to the directory `firmware`.

The next time, only what changed is built again.

The scripts of the `mini` and `demo` samples call this one, with the option `-a` for their program. The system tests do it too, with `tests/system/nuttx/build.sh`. The [firmware](../building/samples/firmware.md#build-it-for-nuttx) page has all the options of the script.

A board can have a script in `src/samples/firmware/nuttx/boards`, for what NuttX does not do. [Add a NuttX board](../building/boards/AddNuttxBoard.md#board-specific-configuration) explains it.

### Changes in NuttX

**Ocre needs a version that is newer than the release 13.1.** With 13.1.1, it does not build. Until there is a newer release, we use the commits of the master branch that are [above](#build-script).

Some corrections are not in the version of NuttX that we use, so they are in `nuttx/patches` of this repository. The build script applies them. For [your own system](../building/application/CustomNuttxApplication.md), apply them once:

| Patch | Without it |
|-------|------------|
| `nuttx-gpio-pintype.patch` ([24216](https://github.com/apache/nuttx/pull/24216)) | A container that wants a [pin](../using/vfs/drivers/gpio.md#names-and-ports-on-nuttx) in a way that the board does not allow can crash NuttX |
| `nuttx-bcmf-gpio.patch` | On the Pico Plus 2 W, the [LED](../building/boards/nuttx/pico_plus2_w.md#led-and-button) only works while `wlan0` is up |
| `nuttx-esp32s3-icache.patch` | NuttX can crash at the start on the ESP32-S3. This depends on the configuration |
| `nuttx-esp-rmt-errors.patch` ([24218](https://github.com/apache/nuttx/pull/24218)) | On the ESP32-S3, a container does not get an error if the LED cannot be changed |
| `nuttx-esp-ws2812-open.patch` ([24218](https://github.com/apache/nuttx/pull/24218)) | On the ESP32-S3, NuttX can crash if another program uses the LED together with a container |
| `nuttx-esp-mbedtls-threading.patch` | With `CONFIG_MBEDTLS_THREADING_C`, which the [remote control](../building/application/NuttxConfiguration.md#remote-control) needs, NuttX does not build for the ESP32-S3 with Wi-Fi |
| `nuttx-tcp-fin.patch` ([24240](https://github.com/apache/nuttx/pull/24240)) | If a device has too few buffers when a server closes a connection, the end of the data is lost, and there is no error. For example, a container that uses the network gets less than what the server has sent |
| `nuttx-tcp-bindtodevice.patch` ([24241](https://github.com/apache/nuttx/pull/24241)) | A container can use the [other network interfaces](../using/vfs/drivers/tcp_server.md#one-network-interface) too, although the option `interface` names one |
| `nuttx-tcp-pollout.patch` | If a device has no free network buffers at the moment when a program wants to send, the program can wait forever. For example, a login with SSH stops when many packets of other computers arrive |
| `nuttx-udp-unread.patch` ([24335](https://github.com/apache/nuttx/pull/24335)) | If a program does not read its UDP socket, the packets for it take all the network buffers. Then nothing else can use the network |
| `nuttx-rp2-wifi-down.patch` | On the Pico Plus 2 W, `ifdown wlan0` stops the whole device, or the network does not work after the next `ifup wlan0` |
| `nuttx-dirfd-type.patch` ([eae229c9](https://github.com/apache/nuttx/commit/eae229c9), [b3d2669e](https://github.com/apache/nuttx/commit/b3d2669e)) | `openat()` and the similar functions accept a file that is not a directory, and use a wrong path |
| `nuttx-gpio-register.patch` | If the board has no interrupt left for a pin, the container is refused. But the next one that wants the same pin never gets a change, also if there is an interrupt again |
| `nuttx-gpio-pull.patch` | A pin with an interrupt always has a resistor that pulls it down, so a button that connects it to the ground does not work. An [output](../using/vfs/drivers/gpio.md#names-and-ports-on-nuttx) that is active when it is low gets a short pulse when the container is created. This also adds the resistors to the pins of the simulator |
| `nuttx-rp23xx-ioexpander.patch` | On the Pico Plus 2 W, a container cannot choose if a pin is an input or an output |
| `nuttx-path-too-long.patch` | If a path is too long, `openat()`, `unlinkat()` and the similar functions use its beginning, which is the path of another file |
| `nuttx-getopt-plus.patch` | If the value of an option is missing, `ocre` says that the option is invalid |
| `nuttx-qemu-bss.patch` | Depending on the size of the firmware, [QEMU](../building/boards/nuttx/qemu.md) needs 8 GB of memory |
| `nuttx-signal-termination.patch` | With `CONFIG_SIG_DEFAULT`, Ctrl-C can end a program in the middle of a function of NuttX. Then its files stay open, so the container of `ocre run` continues to run, or the memory is damaged and NuttX crashes |
| `nuttx-mksyscall-parallel.patch` | With `CONFIG_SIG_SYSCALL_DEFER`, `make -j` can stop with "Permission denied" |
| `nuttx-wrapsymbol-flags.patch` | With `CONFIG_SIG_SYSCALL_DEFER`, NuttX does not build for the ESP32-S3 with Wi-Fi |
| `nuttx-syscall-depend.patch` | If you change a header of NuttX, its wrappers for `CONFIG_SIG_SYSCALL_DEFER` are not compiled again |
| `apps-shell-ctrl-c.patch` ([4501](https://github.com/apache/nuttx-apps/pull/4501)) | With a pipe, Ctrl-C only ends the last program |
| `nuttx-crypto-des.patch` | The crypto of NuttX, which the SSH server needs, always has DES. This adds `CONFIG_CRYPTO_SW_DES`, to leave it out: its license wants an acknowledgement in the advertising of your product |
| `nuttx-task-heap.patch` | With `CONFIG_MM_TASK_HEAP`, NuttX can crash when `ocre` ends |
| `nuttx-wait-signal.patch`, `apps-shell-signal-status.patch` | The exit status of a command after Ctrl-C is 1 and not 130 |
| `nuttx-local-hangup.patch` | After Ctrl-C in `ocre run`, the container can continue to run, and to read the terminal |
| `nuttx-local-closed-files.patch` | `ocred` refuses a request with "Expected 3 file descriptors, but got 0" if the program closes its connection right after it, for example with [`cancel_fd`](../building/application/OcreLibrary.md#cancel-a-call-that-waits) |
| `nuttx-pty-nonblock.patch` | A container with a [pseudo terminal](../using/vfs/drivers/bind.md) can wait for ever, although the driver opens it with `O_NONBLOCK`, also after the other side is closed |
| `nuttx-local-recv-end.patch` | The [remote control](../using/RemoteControl.md#nuttx-and-zephyr) uses all the CPU time after each command, until the client closes its connection |
| `apps-redirection.patch` ([4489](https://github.com/apache/nuttx-apps/pull/4489)) | Some [redirections and pipes](../using/modes/monolithic.md#files-and-pipes) of the shell do not work |
| `apps-dropbear-restart.patch` | If the SSH server is stopped and started again without a restart of the device, NuttX can crash at the next login |
| `nuttx-sim-udp-reuse.patch` | In the simulator, two programs can have the same port for UDP |
| `nuttx-sim-family.patch` ([24217](https://github.com/apache/nuttx/pull/24217)) | In the simulator, a container cannot be a server with the [virtual files](../using/vfs/drivers/tcp_server.md) for the network |
| `nuttx-usrsock-cancel.patch` | In the simulator, NuttX stops if a program ends while it waits for the network |
| `nuttx-usrsock-connect.patch` | In the simulator, a container believes that it is connected while the server has not answered yet |

When our version of NuttX has one of them, we remove the patch.

### NuttX application

Ocre is an application for NuttX, in the directory `nuttx/ocre` of this repository. Its place in the NuttX applications is `apps/system/ocre`. It has these files:

| File | What it does |
|------|--------------|
| `Kconfig` | The [options](#kconfig). They are in the menu of NuttX, in "Application Configuration", "System Libraries and NSH Add-Ons" |
| `Makefile` | Builds the Ocre Library with the runtime engine, and the programs [`ocred` and `ocre`](../using/modes/monolithic.md#on-nuttx), and the [client library](../building/application/ClientLibrary.md) |
| `Make.defs` | Adds the application to the build. It also gives the directories with the public headers to all the other applications, so they can include `<ocre/ocre.h>` and `<ocre/vfs.h>` |

There is nothing else to link: in NuttX, all the applications are in one library. An application of your own only includes the header, and calls the functions.

**The sources.** The application itself has no source code of Ocre. It looks for it in its subdirectory `ocre`:

- If this has a `.git`, the sources are used as they are. This is the case for our script, and for a clone of this repository.
- Otherwise, `make` downloads the commit or tag of `CONFIG_SYSTEM_OCRE_VERSION`, which is the tag of the release in the sources of a release, and `main` in the others, and the runtime engine in the commit of `CONFIG_SYSTEM_OCRE_WAMR_VERSION`.

**The runtime engine.** The archives of GitHub do not have the submodules, so the version of the runtime engine is written twice: as the submodule `wasm-micro-runtime`, and as the default of `CONFIG_SYSTEM_OCRE_WAMR_VERSION`. Both must be the same. If you change the submodule, also change the default in `nuttx/ocre/Kconfig`. The build script compares them, and stops if they are different.

The makefile of the runtime engine for NuttX is written for the package of the NuttX applications. So the Makefile of Ocre sets the options of that package (`CONFIG_INTERPRETERS_WAMR_...`) itself, with the values that the containers need. This is why both cannot be in one firmware.

**The files for POSIX.** Most of the code in `src/platform/posix` is also used on NuttX. The Makefile has the list of files, so add a new one there. [Platform](../how-it-works/Platform.md#nuttx) explains the ones that are different.

### Sample applications

The samples use the Ocre application, and can be used for demonstration or as a starting point for your own system. Each program is an application too:

| Sample | Program | Script |
|--------|---------|--------|
| [mini](../building/samples/mini.md) | `src/samples/mini/nuttx/apps/examples/ocre_mini` | `src/samples/mini/nuttx/build.sh` |
| [demo](../building/samples/demo.md) | `src/samples/demo/nuttx/apps/examples/ocre_demo` | `src/samples/demo/nuttx/build.sh` |
| [firmware](../building/samples/firmware.md) | `src/samples/firmware/nuttx/app` | `src/samples/firmware/nuttx/build.sh` |

## Configuration

This section describes the build-time configuration required for Ocre to work.

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](Versioning.md) explains where they come from, and how a program reads them. `ocre version` prints them. They are not related to the version of NuttX.

### Kconfig

There are several Kconfig options that can be used to configure Ocre. They are described in the `nuttx/ocre/Kconfig` file in this repository. The ones that start with `CONFIG_OCRE_FIRMWARE` belong to the `firmware` sample, and are in `src/samples/firmware/nuttx/app/Kconfig`.

The easiest way to see them is to first build one of the samples, and then open the menu in the build directory:

```sh
make -C build/nuttx menuconfig
```

[Configuration for NuttX](../building/application/NuttxConfiguration.md) describes the most important ones.

The build script makes the configuration again when one of its files changes, and what was changed in the menu is lost. To keep an option, write it to a file, and give the file to the script with `-c`. If an option is there more than once, the last one is used. This is the order:

1. The configuration of the board in NuttX, which the line `# NuttX configuration: NAME` of the board chooses, or `nsh`
2. `prj.conf`, `webclient.conf` and `ssh.conf`, for all the boards
3. `https.conf`, if the file of the board enables the downloads with https
4. The file of the board, in the directory `boards`
5. The files of `-c`
6. The certificates of `-t`, or the [default](../building/samples/firmware.md#https-with-nuttx) for the simulator and QEMU, and what the script of the board adds

If a file of `-c` disables the downloads, https or SSH, the script also removes the options of `webclient.conf`, `https.conf` or `ssh.conf`.

### build-time variables

Some relevant build-time variables are described below. They are variables of the environment:

- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `JOBS`: How many files are compiled at the same time. By default, it is the number of processors.

The images and the certificates are not variables, but the options `-i` and `-t` of the script. The option `CONFIG_OCRE_HTTPS_CA_FILES` has the list of [certificates to trust](../building/application/NuttxConfiguration.md#trusted-certificates), also without the script.

### Storage

In NuttX, the [state information](../how-it-works/StateInformation.md) is in the directory of `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`, `/data/ocre`. The parent directory `/data` must exist when Ocre starts.

There is no partition that the build could write. NuttX formats the flash the first time that it is mounted, for example with the option `autoformat` of littlefs. The `firmware` sample mounts it, if the board does not do it. [Storage](../building/application/NuttxConfiguration.md#storage) has the options.

So the images that you preload are a part of the program: the script puts the `.tar` files into `images.c`. When the firmware starts, it loads each one, as `ocre load` does, if there is no image with the same name. If this fails, the console shows the reason, and `ocred` still runs.

### The files of the build

The script copies these files to `build/firmware`:

| File | What it is |
|------|------------|
| `nuttx` | The program with its debug information, in the format ELF. For the simulator, this is what you start, and for QEMU, the argument of `-kernel` |
| `.config` | All the options that were used |
| `nuttx.uf2`, `nuttx.hex` | For the Pico Plus 2 W, with USB and with a debug probe |
| `nuttx.bin` | For the ESP32-S3 |
| `LICENCE.cypress`, `LICENSE-espressif.txt` | The licenses of the binary parts for Wi-Fi, for the boards that have them |

There is only one file to flash, and it does not change the storage of the board. The page of [each board](../building/Nuttx.md#boards) explains how.
