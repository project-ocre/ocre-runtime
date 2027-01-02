<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Add a Zephyr board

This document is for those who want to use Ocre on a Zephyr board that Ocre does not support yet. It explains what the board needs, and which files to add. [Add a NuttX board](AddNuttxBoard.md) is the same page for that system.

We assume the board is already supported by Zephyr and that you have a working Zephyr build environment set up,
and that you can build at least the hello-world zephyr application.

For more information, check the [Zephyr Getting Started Guide](https://docs.zephyrproject.org/latest/develop/getting_started/index.html) and if your board is not currently supported by Zephyr, check Zephyr's [Board Porting Guide](https://docs.zephyrproject.org/latest/hardware/porting/board_porting.html).

We also assume you are familiar with the instructions in the [Building for Zephyr](../Zephyr.md) document.

## Platform requirements

### Runtime engine

On Zephyr, the runtime engine supports many different architectures, including Arm Cortex-M, Arm Cortex-A, and RISC-V, however most of these are not actively tested. Ocre is tested on Arm Cortex-M33, on Xtensa (ESP32-S3), and in the simulator.

### Memory

Ocre itself needs little RAM. It adds 32 KB to the system heap of Zephyr, or 56 KB with the `ocre` command. Containers can need much more. [Memory](../application/ZephyrConfiguration.md#memory) has the numbers that we have measured.

Some boards have an external RAM (PSRAM). It is slower than the internal one, but much larger, usually 8 MB. With `CONFIG_SHARED_MULTI_HEAP=y`, Ocre puts the images and the memory of the containers there. Enable this option if your board has such a RAM, and if Zephyr has a driver for it. [External RAM](../application/ZephyrConfiguration.md#external-ram) explains it. These boards are examples:

- [Pimoroni Pico Plus 2 W](zephyr/pico_plus2_w.md)
- [B-U585I-IOT02A](zephyr/b_u585i_iot02a.md)
- [ESP32-S3-DevKitC](zephyr/esp32s3_devkitc.md)

The documentation of Zephyr has more about the [Shared Multi Heap](https://docs.zephyrproject.org/latest/kernel/memory_management/shared_multi_heap.html), and about its [heaps](https://docs.zephyrproject.org/latest/kernel/memory_management/heap.html) in general.

### Storage

Ocre runtime uses a filesystem to store container images, container filesystems and volumes.
This information is referred as the "State Information". In Zephyr, we store it in `/lfs/ocre`.

For this reason, we require that a filesystem be mounted in `/lfs` with enough space to store images and directories. This is the standard mount point for littlefs
partitions in Zephyr for most boards. The samples make use of fstab functionality to automatically mount the `storage_partition` in `/lfs`, with their `fstab.overlay` file.

Note that each littlefs directory requires two littlefs blocks, so make sure that you will have plenty of littlefs blocks in this partition.

The devicetree of your board needs a partition with the label `storage_partition`. It can be in the same flash as the firmware, or in another one. Zephyr must be able to read and write it.

For debugging storage issues in Zephyr, it is useful to use the [shell-fs Zephyr sample](https://github.com/zephyrproject-rtos/zephyr/tree/main/samples/subsys/shell/fs).

For more information, check Zephyr's [File Systems](https://docs.zephyrproject.org/latest/services/storage/file_system/index.html) documentation.

#### merged.hex mechanism

The file `merged.hex` has the firmware and the storage partition together, so you can write both at once. This is useful to add images to the build, as the [demo](../samples/demo.md) and [firmware](../samples/firmware.md) samples do.

For this, the build must know at which address the processor sees the flash. This is the property `ranges` of the flash controller in the devicetree. For example, for the [Pico Plus 2 W](https://github.com/zephyrproject-rtos/zephyr/blob/main/boards/pimoroni/pico_plus2/pico_plus2.dtsi), the flash of 16 MB begins at the address `0x10000000`:

```
ranges = <0x0 0x10000000 DT_SIZE_M(16)>;
```

Some boards have this address in the property `reg` instead, which is not correct.

If the storage partition is in another flash chip than the firmware, it depends on the tool if `west flash` can write both.

The chips of Espressif start from an image that `esptool` makes, and not from what is in `zephyr.hex`. For them, the file is `merged.bin`. It begins at the address where the chip looks for its first program, `CONFIG_BOOTLOADER_OFFSET_IN_FLASH`. This is 0 on the ESP32-S3 and `0x1000` on the ESP32. `west flash` knows it, but with `esptool write-flash`, you have to give the address. Check the [esp32s3_devkitc](zephyr/esp32s3_devkitc.md#flash) board.

For more information, check [State information](../../how-it-works/StateInformation.md).

### Network

Ocre does not require networking to run. However, it is recommended to have a network interface for running networked containers and pulling new images from a registry, through the use of the `ocre image pull` command from the [firmware](../samples/firmware.md) sample.

Ocre does not interfere in the network stack or the connection manager. It does not wait for the network to be ready before starting up.

Any network configuration and management is out of scope for Ocre runtime.

## Board-specific configuration

We aim to provide all the [samples for Zephyr](../../containers/samples/README.md#firmware-samples) for each board. The page of each one explains how to use it.

A board needs up to two files in the directory `boards` of each sample, such as `src/samples/mini/zephyr/boards`. Their name is the one of the board in Zephyr, with `_` instead of `/`, for example `esp32s3_devkitc_esp32s3_procpu`:

- `<board>.overlay`, for the devicetree: the `storage_partition`, the source of random numbers, and the external RAM, if Zephyr does not have them yet.
- `<board>.conf`, for the options: for example the network, and `CONFIG_OCRE_MERGE_HEX=y` for a [`merged.hex`](#mergedhex-mechanism).

The files of the supported boards are examples. Begin with the [mini](../samples/mini.md) sample, which needs no network:

```sh
west build -p always -b <board> src/samples/mini/zephyr
west flash
```

When you see its output in the console, go on with the [firmware](../samples/firmware.md) sample.

If you have your own application, you can add Ocre to it, see [Zephyr application](../application/CustomZephyrApplication.md) for more information.

## Documentation

We want to keep documentation for each of the well-supported boards. They are in the `docs/building/boards/zephyr` directory in the Ocre Runtime repository. Also add the page to `docs/README.md`: without this, the build of the website fails. If you want to submit a pull request with your new board addition to Ocre Runtime, make sure that there is a documentation file for your board similar to the other ones already present.
