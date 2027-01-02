<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ESP32-S3-DevKitC-1 with NuttX

The [ESP32-S3-DevKitC-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/index.html) is a small board of Espressif with the **ESP32-S3** microcontroller and Wi-Fi. More information can be found in the [NuttX documentation](https://nuttx.apache.org/docs/latest/platforms/xtensa/esp32s3/boards/esp32s3-devkit/index.html). Ocre also supports it [with Zephyr](../zephyr/esp32s3_devkitc.md).

| Feature | In Ocre |
|---------|---------|
| Two Xtensa LX7 cores | One is used |
| Flash, depending on the [module](#modules) | 4 MB for the firmware, and 12 MB for the images, volumes and containers, with littlefs in `/data` |
| 512 KB of internal RAM | Used by NuttX |
| 8 MB of external RAM (PSRAM) | Used by the programs of NuttX, and by the [containers](#memory) |
| Wi-Fi | For `ocre pull` and for the containers |
| Bluetooth | Not used |
| LED with colors, and the BOOT button | Used by the containers, as [`led0` and `sw0`](#led-and-button) |

## Modules

This board is sold with different modules. The name of the module is on its metal cover. The build has to know which one it is:

| Module | Options for the build |
|--------|-----------------------|
| ESP32-S3-WROOM-2-N32R8V | None. This is the default |
| ESP32-S3-WROOM-1-N16R8 | `-c src/samples/firmware/nuttx/boards/esp32s3-devkit-n16r8.conf` |

All of this was tested with the first one. The second one was only built. The others have less flash or less external RAM than what this configuration needs.

## Build

Use the [tools for NuttX](../../Nuttx.md#tools). From the root of the repository, with the images that you need:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world esp32s3-devkit
```

The result is `build/firmware/nuttx.bin`. It includes the libraries of Espressif for Wi-Fi, which are only available as binary files. They have the Apache-2.0 license. If you give the firmware to others, also give them [all its licenses](../../../contributing/Sbom.md#the-licenses-for-the-users-of-a-firmware), or at least `build/firmware/LICENSE-espressif.txt`.

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built in the same way, each with its own script, such as `src/samples/mini/nuttx/build.sh esp32s3-devkit`. They were only built for this board, not run on it.

## Flash

Connect the USB connector of the board with the name `UART` to your computer, and use [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/):

```sh
python3 -m venv ~/esptool-venv
~/esptool-venv/bin/pip install esptool
~/esptool-venv/bin/esptool --chip esp32s3 --baud 921600 write-flash 0x0 build/firmware/nuttx.bin
```

On Windows:

```bat
py -m venv esptool-venv
.\esptool-venv\Scripts\pip install esptool
.\esptool-venv\Scripts\esptool --chip esp32s3 --baud 921600 write-flash 0x0 build\firmware\nuttx.bin
```

Its own virtual environment is necessary because Ubuntu and Debian do not let `pip` change the Python packages of the system.

This only writes the firmware. The images, volumes and containers in `/data` stay. The first time, NuttX formats this part of the flash.

## Serial console

The console is also in the USB connector with the name `UART`, with a speed of 115200 baud:

```sh
picocom -b 115200 /dev/ttyUSB0
```

The name of the device can be different on your computer. Press Enter to see the prompt, and run a container. `ocred` is already running:

```
nsh> ocre run hello-world
```

## Wi-Fi

It is the same as on the [Pico Plus 2 W](pico_plus2_w.md#wi-fi), also for the [downloads from a registry](pico_plus2_w.md#download-from-a-registry). The chip only supports 2.4 GHz.

While it connects, the console can show many lines with `heap_caps_free: ... routing to free()`. They come from the libraries of Espressif, and are harmless.

## Memory

The chip has internal RAM, and the module has a larger external one, which is slower:

| Memory | What is there |
|--------|---------------|
| External RAM | The heap of the programs: everything of `ocred` and of the containers, such as the images that are loaded, the linear memory, the logs, and also the stacks |
| Internal RAM | NuttX with its drivers, the network and the Wi-Fi |

`CONFIG_ESP32S3_SPIRAM_USER_HEAP` in the file of the board does this. So a container needs almost nothing of the internal RAM: with our small test program, which has 128 KB of linear memory, each one used 252 KB of the external RAM and 0.5 KB of the internal one. With the Wi-Fi connected, 186 KB of the internal RAM were free.

How much a container needs depends on its image. To reduce it, check [Writing containers](../../../containers/WritingContainers.md#memory). The command `free` shows both heaps: `Umem` is the external RAM, and `Kmem` the internal one.

[Flash and memory](../../FlashAndMemory.md) has what the firmware itself needs, for all the samples.

## LED and button

For a container, they are [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `sw0`. The LED can have any color. Here, it is white, and not very bright. Build the [example](../../../using/vfs/drivers/gpio.md#blink), and run it:

```
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

There are [two versions of the board](../zephyr/esp32s3_devkitc.md#led), and the LED is not on the same pin. NuttX itself assumes 1.0, but this firmware is for 1.1. If the LED does not light, build it for 1.0 with the option `-c src/samples/firmware/nuttx/boards/esp32s3-devkit-v1.0.conf`.

### Other pins

A container can also use the pins of the headers that nothing else on the board needs: 1 to 18, 21, 39 to 42, 45 to 47, and the one of 38 and 48 that is not the LED. They have no [name](../../../using/vfs/drivers/gpio.md#names), so use the number. For example, with another LED on the pin 4:

```
nsh> ocre run --rm -D /dev/led=gpio,port=gpio0,pin=4,out -D /dev/tick=timer,every=500 blink:1.0
```

The pins 3, 45 and 46 also tell the chip how to start. So what is connected to them must not change their level while the board starts.

## Random numbers

The random numbers come from the hardware. Espressif [only guarantees](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/random.html) that nobody can predict them while Wi-Fi or Bluetooth is running, because the noise of the radio is their main source. For the downloads with https, this is always so, because they use Wi-Fi. The [SSH server](../../../using/RemoteShell.md#nuttx) creates its key when it starts for the first time, so connect the board before. If your own application creates keys, also do it while Wi-Fi is running.

## Storage

NuttX mounts a part of the flash in `/data`, with littlefs. `CONFIG_ESP32S3_STORAGE_MTD_OFFSET` is where it starts, after the 4 MB for the firmware, and `CONFIG_ESP32S3_STORAGE_MTD_SIZE` its size, 12 MB. To change them, use a file with these options and `-c`.

## Test

To check that everything works on your board, run the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-a-real-board).

## Your own application

The file `src/samples/firmware/nuttx/boards/esp32s3-devkit.conf` has what this board needs: the module, the external RAM, the flash for the storage and the stacks. Add these options to the configuration of your [application](../../application/CustomNuttxApplication.md).

## Limitations

- Containers with [AOT](../../../containers/WritingContainers.md#aot-images) images were not tested on this board.
- When the chip starts, it writes `SHA-256 comparison failed` and `Attempting to boot anyway`. This is normal for a firmware of NuttX without a bootloader.
- The secure boot and the flash encryption of the ESP32-S3 are not used.
