<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Add a NuttX board

This document is for those who want to use Ocre on a NuttX board that Ocre does not support yet. It explains what the board needs, and which files to add. [Add a Zephyr board](AddZephyrBoard.md) is the same page for that system.

We assume the board is already supported by NuttX and that you can build the NuttX shell (NSH) for it, and run it there.

For more information, check the [list of boards](https://nuttx.apache.org/docs/latest/platforms/index.html) of NuttX and if your board is not there, check NuttX's [porting guide](https://nuttx.apache.org/docs/latest/guides/port.html).

We also assume you are familiar with the instructions in the [Building for NuttX](../Nuttx.md) document.

## Platform requirements

### Runtime engine

On NuttX, the runtime engine supports many different architectures, however most of these are not actively tested. Ocre is tested on Arm Cortex-M33, on Arm Cortex-A7, on Xtensa (ESP32-S3), and in the simulator.

Only the flat build of NuttX (`CONFIG_BUILD_FLAT`) is supported, where the system and the applications are one program.

### Memory

Ocre itself requires little RAM. Containers, on the other hand, might require much more memory depending on the application. [Memory](../application/NuttxConfiguration.md#memory) has the numbers that we have measured.

Everything is in the heap of the programs. If your board has an external PSRAM chip, enable it in NuttX, and make it this heap, or a part of it. It is usually a lot more memory than the internal RAM (commonly 8 MB), but it is slower.

These boards have an external RAM, and [their options](../application/NuttxConfiguration.md#external-ram) are an example:

- [Pimoroni Pico Plus 2 W](nuttx/pico_plus2_w.md)
- [ESP32-S3-DevKitC-1](nuttx/esp32s3_devkitc.md)

### Storage

Ocre uses a file system to store container images, container filesystems and volumes. This information is referred as the "State Information". In NuttX, we store it in `/data/ocre`.

For this reason, we require that a file system be mounted in `/data`, with enough space to store images and directories. We recommend littlefs. Each littlefs directory requires two littlefs blocks, so make sure that you will have plenty of them.

There is no common place for this in NuttX. Some boards mount a part of their flash by themselves, as the `esp32s3-devkit` does with the options `CONFIG_ESP32S3_STORAGE_MTD_OFFSET` and `CONFIG_ESP32S3_STORAGE_MTD_SIZE`. Others only register a device in `/dev`, such as `/dev/rpflash` on the Pico Plus 2 W. For these, the `firmware` sample mounts it, with its own options:

| Option | What it is |
|--------|------------|
| `CONFIG_OCRE_FIRMWARE_FILESYSTEM` | The file system to mount, such as `littlefs`. Without it, the board has to do it |
| `CONFIG_OCRE_FIRMWARE_DEVICE` | Where it is, such as `/dev/rpflash` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_OPTIONS` | Its options, such as `autoformat` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_POINT` | By default, `/data` |
| `CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE` | In bytes. Use a part of the RAM as if it were a flash, for a board without one |
| `CONFIG_OCRE_FIRMWARE_FLASH_FILE` | Only for the simulator: the [file](nuttx/simulator.md#keep-the-flash) with the content of the flash |

If the firmware is in the same flash, leave enough room for it. Our two boards have 4 MB for the firmware.

For more information, check [State information](../../how-it-works/StateInformation.md).

### Network

Ocre needs the network of NuttX with local sockets, but not a network interface. However, it is recommended to have one for running networked containers and pulling new images from a remote server, with the `ocre image pull` command from the [firmware](../samples/firmware.md) sample.

Ocre does not interfere in the network stack. It does not wait for the network to be ready before starting up.

Any network configuration and management is out of scope for Ocre.

## Board-specific configuration

All the samples use the script of the [firmware](../samples/firmware.md#build-it-for-nuttx) sample, and the same file for a board. So one file is enough for the three samples. Check their documentation for their specific usage and requirements:

- [`src/samples/mini/nuttx`](../samples/mini.md)
- [`src/samples/demo/nuttx`](../samples/demo.md)
- [`src/samples/firmware/nuttx`](../samples/firmware.md)

First, write the file with the options of your board, and give it to the script with `-c`. It works with any board of NuttX. The file needs these parts:

- A line with the name of the configuration of NuttX to start from, such as `# NuttX configuration: wifi`. Without it, this is `nsh`.
- Where the [storage](#storage) is.
- The network, if there is one.
- The external RAM, if there is one.
- The [stacks](../application/NuttxConfiguration.md#stacks), if the ones of the board are too small.

For example, this is a board of QEMU with an Arm Cortex-M33 and 4 MB of RAM. It has no flash and no network, so 1 MB of the RAM is used as the flash. Save it as `my-board.conf`:

```text
# NuttX configuration: nsh

# The flash: 1 MB of the RAM, with littlefs
CONFIG_MTD=y
CONFIG_RAMMTD=y
CONFIG_FS_LITTLEFS=y
CONFIG_FS_LITTLEFS_NAME_MAX=128
CONFIG_OCRE_FIRMWARE_FILESYSTEM="littlefs"
CONFIG_OCRE_FIRMWARE_DEVICE="/dev/ramflash"
CONFIG_OCRE_FIRMWARE_MOUNT_OPTIONS="autoformat"
CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE=1048576

# All the RAM of the board
CONFIG_RAM_SIZE=4194304

# There is no network device, only the loopback
CONFIG_NETDEV_LATEINIT=y

# If a long command arrives at once, what does not fit here is lost
CONFIG_CMSDK_UART0_RXBUFSIZE=1024
```

This needs [QEMU 9.2 or newer](nuttx/qemu.md#build).

Then build the firmware, with the name that the board has in NuttX, and start it:

```sh
src/samples/firmware/nuttx/build.sh -c my-board.conf -i hello-world mps2-an521
qemu-system-arm -M mps2-an521 -nographic -kernel build/firmware/nuttx
```

If an option needs another one that is not there, the script stops with `NuttX did not accept`, and the name of the option.

When it works, add the file to the repository, with the name of the board: `src/samples/firmware/nuttx/boards/BOARD.conf`. Then the script does not need `-c` anymore. Also add the name to the list in `usage()` of `build.sh`.

If the board needs something that is not in NuttX, such as the firmware of its Wi-Fi chip, or a file in another format, add a script `BOARD.sh` next to it. It can replace these functions of `build.sh`:

| Function | When it is called | For example |
|----------|-------------------|-------------|
| `add_options` | Before the configuration. It can add lines to `extra.conf` in the build directory | `pimoroni-pico-plus-2-w.sh` downloads the firmware of the Wi-Fi chip, and tells NuttX where it is |
| `prepare_sources` | After the configuration, before `make` | `esp32s3-devkit.sh` downloads the libraries of Espressif |
| `finish` | After `make`. It copies what is needed to flash the board to the directory `firmware` | Both copy the file for the flash, and the licenses |

The LED and the button of the board are pins with the names `led0` and `sw0`, as with Zephyr. `src/samples/firmware/nuttx/app/pins.c` registers them. The button works if the board supports `CONFIG_ARCH_IRQBUTTONS`, and a LED of the type WS2812 with `CONFIG_WS2812`. For another LED, add its code there. Without a LED and a button, the two pins are only connected to each other, as in the simulator.

If you have your own application, you can add Ocre to it, see [Custom NuttX Application](../application/CustomNuttxApplication.md) for more information.

## Documentation

We want to keep documentation for each of the well-supported boards. They are in the `docs/building/boards/nuttx` directory in the Ocre Runtime repository. Also add the page to `docs/README.md`: without this, the build of the website fails. If you want to submit a pull request with your new board addition to Ocre Runtime, make sure that there is a documentation file for your board similar to the other ones already present.
