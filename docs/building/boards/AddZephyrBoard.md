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

Ocre runtime itself requires little RAM memory to work. By default, it adds 32KB to the system heap of Zephyr, and it also needs memory for the stacks and for `malloc(3)`. Containers, on the other hand might require much more memory depending on the application.

In some systems, there is an external PSRAM chip with some extra RAM memory mapped to the system's address space. This provides usually a lot more memory than the internal RAM (commonly 8MB), however this memory is slow compared to the internal RAM and usually cannot be used for drivers or special functionality (i.e. atomic variables, etc.).

Some of the example boards are:

- [Pimoroni Pico Plus 2 W](zephyr/pico_plus2_w.md)
- [B-U585I-IOT02A](zephyr/b_u585i_iot02a.md)
- [ESP32-S3-DevKitC](zephyr/esp32s3_devkitc.md)

but there are a few more that are still not supported in Zephyr.

On these platforms, it is common for Zephyr to be built with the [Shared Multi Heap](https://docs.zephyrproject.org/latest/kernel/memory_management/shared_multi_heap.html) functionality which allows the application to choose which heap to use for different purposes.

Ocre uses `malloc()` for its own data. The memory of the containers is in the external RAM if `CONFIG_SHARED_MULTI_HEAP` is enabled. Otherwise, it also comes from `malloc()`.

Make sure that if your board contains multi tiered memory (i.e. an external PSRAM chip), `CONFIG_SHARED_MULTI_HEAP` is properly set up and configured in Zephyr, so we can make use of all the extra RAM available to the system.

For more information, check Zephyr's [Memory Heap](https://docs.zephyrproject.org/latest/kernel/memory_management/heap.html) documentation.

### Storage

Ocre runtime uses a filesystem to store container images, container filesystems and volumes.
This information is referred as the "State Information". In Zephyr, we store it in `/lfs/ocre`.

For this reason, we require that a filesystem be mounted in `/lfs` with enough space to store images and directories. This is the standard mount point for littlefs
partitions in Zephyr for most boards. The samples make use of fstab functionality to automatically mount the `storage_partition` in `/lfs`, with their `fstab.overlay` file.

Note that each littlefs directory requires two littlefs blocks, so make sure that you will have plenty of littlefs blocks in this partition.

In some platforms, the `storage_partition` is in the same (usually internal) Flash memory that has the Zephyr OS and the application firmware itself. On other platforms, the `storage_partition` is in a separate Flash memory partition accessed through a separate SPI flash controller. Ocre supports both scenarios, as long as the `storage_partition` is usable in Zephyr.

Make sure you have a `storage_partition` defined in your board's device tree overlay files. And that Zephyr can mount this partition, read and write to it.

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

We aim to provide at least the three samples for each board. Check their documentation for their specific usage and requirements:

- [`src/samples/mini/zephyr`](../samples/mini.md)
- [`src/samples/demo/zephyr`](../samples/demo.md)
- [`src/samples/firmware/zephyr`](../samples/firmware.md)

Some of these samples might require special configuration for your board. These are added to the overlay files in the samples directories.

This is also the place to put board-configuration specifics that are not included in Zephyr upstream.

Check the ocre-runtime repository for files in `src/samples/*/zephyr/boards` and check some of the currently supported boards.

Add your board files in case you require any special configuration for each of these samples.

You can now proceed to build each of the Ocre samples for your new board. Check their documentation for more information.

If you have your own application, you can add Ocre to it, see [Zephyr application](../application/CustomZephyrApplication.md) for more information.

## Documentation

We want to keep documentation for each of the well-supported boards. They are in the `docs/building/boards/zephyr` directory in the Ocre Runtime repository. Also add the page to `docs/README.md`: without this, the build of the website fails. If you want to submit a pull request with your new board addition to Ocre Runtime, make sure that there is a documentation file for your board similar to the other ones already present.
