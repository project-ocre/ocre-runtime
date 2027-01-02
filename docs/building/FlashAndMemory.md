<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Flash and memory

This page shows how much flash and RAM our samples need, so you can see if Ocre fits on your device. The [containers](#the-containers) need memory too.

These numbers are from January 2027. 1 KB is 1024 bytes. For the boards with an Arm processor, your own build prints them at its end. For the ESP32-S3, it prints the parts of the memory, and some of them overlap.

## The samples

The first number is the flash, and the second one is the internal RAM that is always in use:

| Board | System | [`mini`](samples/mini.md) | [`demo`](samples/demo.md) | [`firmware`](samples/firmware.md) |
|-------|--------|------|------|------|
| [Pico Plus 2 W](boards/nuttx/pico_plus2_w.md) | NuttX | 933 KB, 134 KB | 1092 KB, 136 KB | 1181 KB, 146 KB |
| [Pico Plus 2 W](boards/zephyr/pico_plus2_w.md) | Zephyr | 334 KB, 87 KB | 341 KB, 107 KB | 1304 KB, 374 KB |
| [ESP32-S3-DevKitC-1](boards/nuttx/esp32s3_devkitc.md) | NuttX | 1336 KB, 168 KB | 1482 KB, 168 KB | 1646 KB, 179 KB |
| [ESP32-S3-DevKitC-1](boards/zephyr/esp32s3_devkitc.md) | Zephyr | 507 KB, 155 KB | 494 KB, 172 KB | 1529 KB, 365 KB |
| [B-U585I-IOT02A](boards/zephyr/b_u585i_iot02a.md) | Zephyr | 345 KB, 85 KB | 353 KB, 105 KB | 977 KB, 316 KB |

The samples are not the same on both systems, so do not compare the systems with them:

- **`mini` and `demo` on NuttX** have the shell of NuttX, Wi-Fi and [SSH](../using/RemoteShell.md#nuttx). On Zephyr, they have none of these.
- **`firmware`** has a shell, the network and SSH on both systems, and also the `ocre` command, [https](../using/Images.md), and the [certificates of a release](samples/firmware.md#the-firmware-of-a-release). It was measured without images, and on the B-U585I-IOT02A without a shield for the network.
- **`firmware` can check [signatures](../using/SignedImages.md), but it does not refuse any image,** because `CONFIG_OCRE_ONLY_SIGNED_IMAGES` is off. With a [key that you trust](../using/SignedImages.md#trust-a-key), `ocre image inspect` shows if it has signed an image.
- **The RAM of `firmware` on Zephyr** includes 128 KB for the stacks of the containers and of the `ocre` commands, and 96 KB on the ESP32-S3. The build reserves this memory, even if no container runs. On NuttX, nothing is reserved: each container gets its stack when it starts, and on these boards, it is in the external RAM.

The flash is for the firmware. In `mini`, and in `demo` on NuttX, this includes their images: 11 KB and 154 KB. All the other images, and the containers, are in the storage, which is not in these numbers.

## What each part needs

In `firmware` for the Pico Plus 2 W, again with the flash first:

| Part | NuttX | Zephyr |
|------|-------|--------|
| The client, which is the [`ocre` command](../using/cli/ocre.md) | 27 KB, 0.3 KB | 32 KB, 0 KB |
| [SSH](../using/RemoteShell.md) | 175 KB, 4 KB | 35 KB, 27 KB |
| [Remote control](../using/RemoteControl.md) | 17 KB, 0.4 KB | 17 KB, 2 KB |
| The check of [signatures](../using/SignedImages.md), with P-384 and P-521 | 7 KB, 0 KB | 15 KB, 0 KB |

The remote control is not in the sample, so it was added. SSH and the signatures were left out, each one alone, and so was the client on NuttX. On Zephyr, the client has no option of its own, so its size is from the linker map of the complete firmware.

Some of them share libraries, so if you leave out several, you can save more than the sum. A connection needs more memory while it is open.

The configuration for [NuttX](application/NuttxConfiguration.md) and [Zephyr](application/ZephyrConfiguration.md) has the option for each part.

## The containers

Each container needs its linear memory, which the program decides, and some memory for the runtime engine and its stacks. On the boards above, most of this is in the external RAM, except for `mini` and `demo` on the B-U585I-IOT02A, which only use the internal RAM:

- [Memory on NuttX](application/NuttxConfiguration.md#memory)
- [Memory on Zephyr](application/ZephyrConfiguration.md#memory)
- [How to make the memory of a container smaller](../containers/WritingContainers.md#memory)
