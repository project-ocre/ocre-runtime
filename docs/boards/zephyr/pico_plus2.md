<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr Board: `pico_plus2`

The [Pimoroni Pico Plus 2](https://shop.pimoroni.com/products/pimoroni-pico-plus-2) is a small board with the Raspberry Pi **RP2350B** microcontroller. More information can be found in the [Zephyr documentation](https://docs.zephyrproject.org/latest/boards/pimoroni/pico_plus2/doc/index.html).

| Feature | In Ocre |
|---------|---------|
| Two Arm Cortex-M33 cores | One is used, as `pico_plus2/rp2350b/m33_0` |
| Two RISC-V Hazard3 cores, instead of the Arm ones | Not supported |
| 16 MB of flash | 4160 KB for the firmware, and 8 MB for the [storage partition](../../BuildSystemZephyr.md#storage-partition) |
| 520 KB of internal RAM | Used by the firmware, and by the containers if there is no driver for the external RAM |
| 8 MB of external RAM (PSRAM) | Used by the containers, but it [needs a driver](#external-ram) |
| Wi-Fi, only in the Pico Plus 2 W | Not supported yet, because this variant is not in Zephyr. Everything else works in the same way |

There is no network, so `ocre pull` cannot be used. The images have to be [preloaded](#build).

## Build

Start with [Get Started with Zephyr](../../GetStartedZephyr.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, with the images that you need:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0 src/samples/firmware/zephyr -- -DCONFIG_OCRE_MERGE_HEX=y "-DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm;blinky.wasm"
```

`CONFIG_OCRE_MERGE_HEX` puts the images in `build/zephyr/merged.hex`, together with the firmware. The samples do not enable it for this board.

The [mini](../../samples/mini.md) sample does not need it, because its image is in the firmware.

## External RAM

The driver for the external RAM is not in Zephyr 4.5.1, which is the version in `west.yml`. It is in [this pull request](https://github.com/zephyrproject-rtos/zephyr/pull/130558). To use it before it is in a release, add it to your copy of Zephyr, from the directory of the west workspace:

```sh
curl -L -o psram.diff https://github.com/zephyrproject-rtos/zephyr/pull/130558.diff
git -C zephyr apply -C1 --exclude='doc/*' "$PWD/psram.diff"
```

Then build again. Ocre finds the driver, and enables `CONFIG_MEMC` and `CONFIG_SHARED_MULTI_HEAP`. The images and the memory of the containers are then in the external RAM, at the address `0x11000000`.

Without the driver, everything is in the internal RAM, and very little fits:

| Sample | Internal RAM | External RAM |
|--------|--------------|--------------|
| `mini` | Works | Works |
| `demo` | The part with two containers at the same time fails | Works |
| `firmware` | One container of the size of `blinky.wasm` | Several containers. The limit is the memory for [their stacks](../../ZephyrConfiguration.md#limits), which is always in the internal RAM |

If there is not enough memory, the console shows `allocate memory failed` or `allocate linear memory failed`.

## Flash

### With a debug probe

This is the only way to write the images. Connect a probe, such as the [Raspberry Pi Debug Probe](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html), to the debug connector of the board, and install [probe-rs](https://probe.rs).

The first time, and when the images change, write everything:

```sh
west flash --runner probe-rs --reset --hex-file build/zephyr/merged.hex
```

This takes more than 6 minutes, because it writes the whole storage partition. It also removes everything that the containers have saved.

To write only the firmware, which takes less than a minute:

```sh
west flash --runner probe-rs --reset
```

If `west` is in a Devcontainer that cannot access the probe, use probe-rs directly on your computer:

```sh
probe-rs download --chip RP235x --binary-format hex build/zephyr/merged.hex
probe-rs reset --chip RP235x
```

Without `--runner`, `west flash` uses OpenOCD. This needs the version of OpenOCD from Raspberry Pi.

### With USB

This only writes the firmware, so it is useful for the `mini` sample, or to update the firmware later:

1. Hold the BOOT button while you connect the board to the computer. It appears as a USB disk.
2. Copy `build/zephyr/zephyr.uf2` to it.

## Serial console

The console is not in the USB connector of the board. It is a UART of 3.3 V, with a speed of 115200 baud. Connect it to a serial adapter, or to the UART connector of the debug probe:

| Board | Adapter |
|-------|---------|
| GP0 (TX) | RX |
| GP1 (RX) | TX |
| GND | GND |

```sh
picocom -b 115200 /dev/ttyACM0
```

The name of the device can be different on your computer. With the `firmware` sample, press Enter to see the prompt, and run a container:

```
ocre:~$ ocre run hello-world.wasm
```

## Test

To check that everything works on your board, run the test of the [command line](../../tests/SystemTests.md#on-a-real-board).

## Limitations

- `CONFIG_TEST_RANDOM_GENERATOR` is enabled, so the random numbers can be predicted. Do not use them for security.
- Containers with [AOT](../../ZephyrConfiguration.md#aot) images were not tested on this board.
