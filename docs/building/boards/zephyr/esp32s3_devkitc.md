<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ESP32-S3-DevKitC-1 with Zephyr

The [ESP32-S3-DevKitC-1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/index.html) is a small board of Espressif with the **ESP32-S3** microcontroller. More information can be found in the [Zephyr documentation](https://docs.zephyrproject.org/latest/boards/espressif/esp32s3_devkitc/doc/index.html). Ocre also supports it [with NuttX](../nuttx/esp32s3_devkitc.md).

| Feature | In Ocre |
|---------|---------|
| Two Xtensa LX7 cores | One is used, as `esp32s3_devkitc/esp32s3/procpu` |
| Flash, depending on the module | 8 MB are used: 4 MB for the firmware, and 4 MB for the [storage partition](../../Zephyr.md#storage-partition). It [can be larger](#storage) |
| 512 KB of internal RAM | Used by the firmware, and by the stacks of the [containers](#memory) |
| External RAM (PSRAM), depending on the module | Used by the containers |
| Wi-Fi | Supported by the `firmware` sample. It needs [libraries of Espressif](#wi-fi) |
| Bluetooth | Not used |
| LED with colors, and the BOOT button | Used by the containers, as [`led0`](#led) and `sw0` |

## Modules

This board is sold with different modules. The name of the module is on its metal cover, and the last part of it tells how much memory it has: `N` is the flash, and `R` the external RAM, both in MB. The build has to know the external RAM:

| Module | Options for the build |
|--------|-----------------------|
| With `R8` in its name, such as N8R8, N16R8 and N32R8V | None. This is the default |
| With `R2`, such as N8R2 | `-S espressif-psram-2M -- -DCONFIG_SPIRAM_MODE_QUAD=y` |
| Without `R`, such as N8 | `-- -DCONFIG_ESP_SPIRAM=n`, and only the `mini` sample |

The modules with quad flash and with octal flash (the WROOM-2, such as N32R8V) use the same firmware. It finds out which one it is when it starts.

If the configured external RAM is not there, the firmware stops when it starts, before the prompt. The console shows `PSRAM chip is not connected, or wrong PSRAM line mode` and `Failed to Initialize external RAM, aborting`. Flash a firmware for your module, nothing is broken.

Without external RAM, the `firmware` sample starts and connects to Wi-Fi, but there is no room for a container: `ocre run` shows nothing, or `Failed to create container`, and the log has `allocate linear memory failed`.

All of this was tested with an N32R8V module, also without its external RAM. The option for `R2` was only built. A module with less than 8 MB of flash, such as N4R2, needs other partitions.

## Build

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. It needs the toolchain `xtensa-espressif_esp32s3_zephyr-elf`, which is in the Devcontainer.

Wi-Fi needs libraries of Espressif that are only available as binary files. Download them once, from the directory of the west workspace:

```sh
west blobs fetch hal_espressif
```

They have the [Apache-2.0 license](https://github.com/zephyrproject-rtos/hal_espressif/blob/cc81db00233af6020f2fea9fbb0d0098fb3d0d86/zephyr/blobs/license.txt). The build puts their license, and the one of the Wi-Fi part with source code, in `build/LICENSE-*.txt`. If you give the firmware to others, also give them [all its licenses](../../../contributing/Sbom.md#the-licenses-for-the-users-of-a-firmware), or at least these files.

Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with the images that you need:

```sh
west build -p always -b esp32s3_devkitc/esp32s3/procpu src/samples/firmware/zephyr -- "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;cat"
```

To download images with [https](../../samples/firmware.md#https-with-zephyr), also add the certificates that you trust, with `OCRE_HTTPS_CA_FILES`.

The `mini` and `demo` samples do not use Wi-Fi, so they do not need its libraries.

## Flash

Connect the USB connector of the board with the name `UART` to your computer. The first time, and when the images change, write everything:

```sh
west flash --bin-file build/zephyr/merged.bin
```

This takes about 2 minutes, because it writes the whole storage partition. It also removes everything that the containers have saved.

To write only the firmware, which takes about 20 seconds:

```sh
west flash
```

If there are several serial ports, choose one with `--esp-device /dev/ttyUSB0`.

If `west` is in a Devcontainer that cannot access the board, use [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/) directly on your computer:

```sh
python3 -m venv ~/esptool-venv
~/esptool-venv/bin/pip install esptool
~/esptool-venv/bin/esptool --baud 921600 write-flash 0x0 build/zephyr/merged.bin
```

On Windows:

```bat
py -m venv esptool-venv
.\esptool-venv\Scripts\pip install esptool
.\esptool-venv\Scripts\esptool --baud 921600 write-flash 0x0 build\zephyr\merged.bin
```

Its own virtual environment is necessary because Ubuntu and Debian do not let `pip` change the Python packages of the system.

This is also faster, because it compresses the data.

## Serial console

The console is also in the USB connector with the name `UART`, with a speed of 115200 baud:

```sh
picocom -b 115200 /dev/ttyUSB0
```

The name of the device can be different on your computer. With the `firmware` sample, press Enter to see the prompt, and run a container:

```
ocre:~$ ocre run hello-world
```

## Wi-Fi

Look for the networks, and connect to yours. The chip only supports 2.4 GHz:

```
ocre:~$ wifi scan
ocre:~$ wifi connect -s "NETWORK" -k 1 -p "PASSWORD"
```

`-k` is the security of the network. `1` is WPA2, and `wifi connect --help` shows the others. The password is visible in the console, and in its history until the next reset.

The board gets its address with DHCP. After some seconds, it is in the output of `net ipv4`. If there is none after 20 seconds, type `wifi disconnect`, and connect again: after a restart of the board, the router can still have the old connection.

If Wi-Fi is lost during `ocre pull` or `ocre load`, the command fails immediately, and nothing is left of the image. Type it again when the board is connected. If the access point disappears, the board connects again when it is back.

To use the shell with the network, and not only with the serial port, start the [SSH server](../../../using/RemoteShell.md#zephyr).

### Download from a registry

Almost all registries, such as `ghcr.io` of GitHub, only have [https](../../samples/firmware.md#https-with-zephyr). The firmware needs the certificates of the authorities that you trust, so choose them when you build it. The [firmware of a release](../../samples/firmware.md#the-firmware-of-a-release) already has them. These two are the ones for `ghcr.io`: the first one for the server with the programs, and the second one for the registry itself. They can change, and then the message has the name of the server. [This table](../../samples/firmware.md#the-firmware-of-a-release) has the ones of other registries. The Devcontainer already has the files of these two:

```sh
west build -p always -b esp32s3_devkitc/esp32s3/procpu src/samples/firmware/zephyr -- "-DOCRE_HTTPS_CA_FILES=/etc/ssl/certs/ISRG_Root_X1.pem;/etc/ssl/certs/Sectigo_Public_Server_Authentication_Root_R46.pem"
```

After you flash it and connect to the network:

```
ocre:~$ ocre pull ghcr.io/project-ocre/samples/hello-world:0.9
ocre:~$ ocre run --rm ghcr.io/project-ocre/samples/hello-world:0.9
```

### Load a file

An [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built can also come from your computer:

```
ocre:~$ ocre load http://192.168.1.2:8000/hello.tar
ocre:~$ ocre run hello:1.0
```

For this example, start a web server on your computer, in the directory of `hello.tar`:

```sh
python3 -m http.server 8000
```

### Save the password

The password is not saved, so connect again after each reset. Zephyr can save it, with these options:

```
CONFIG_WIFI_CREDENTIALS=y
CONFIG_SETTINGS=y
CONFIG_SETTINGS_FILE=y
CONFIG_SETTINGS_FILE_PATH="/lfs/settings"
CONFIG_FILE_SYSTEM_INIT_PRIORITY=80
```

The last one mounts the storage before Zephyr looks for the networks. Without it, Zephyr finds none after a reset.

Then add the network once, and connect with a shorter command after a reset:

```
ocre:~$ wifi cred add -s "NETWORK" -k 1 -p "PASSWORD"
ocre:~$ wifi cred auto_connect
```

The password is in the flash without encryption. Everybody with the board can read it.

## Memory

The chip has internal RAM, and the module can have a larger external one, which is slower:

| Memory | What is there |
|--------|---------------|
| External RAM | The images that are loaded, the linear memory of the containers, the other data of the runtime engine for them, and their logs |
| Internal RAM | The firmware, the network, the lists and settings of Ocre, and the stacks, with 8 KB for each container that runs and for each `ocre` command that runs at the same time |

So there is a lot of room for the memory of the containers, and **the internal RAM limits how many of them can run at the same time**. In the `firmware` sample, `CONFIG_HEAP_MEM_POOL_SIZE` reserves 96 KB of it for the stacks. This was enough for 8 containers of a small test program, with the Wi-Fi connected and while a user of SSH had a second shell. Another one then fails with `Failed to create the thread of the container`, and the others continue to run. Containers that open many files or connections can reach [other limits](../../application/ZephyrConfiguration.md#limits) before.

About 50 KB of the internal RAM are left for everything else. TLS, which https and SSH need, does not use them: it is in the external RAM, with [`CONFIG_OCRE_TLS_EXTERNAL_RAM`](../../application/ZephyrConfiguration.md#downloads-with-https). So a download with https also works while 8 containers run.

With a module without external RAM, only the `mini` sample can be used. There, everything is in the internal RAM.

[Memory](../../application/ZephyrConfiguration.md#memory) explains how much a container needs, and how to measure it.

[Flash and memory](../../FlashAndMemory.md) has what the firmware itself needs, for all the samples.

## LED

The LED of the board is a WS2812, which can have any color. For a container, it is a [pin](../../../using/vfs/drivers/gpio.md) with the name `led0`, that is on or off. It is then white, and not very bright. Build the [example](../../../using/vfs/drivers/gpio.md#blink), and run it:

```
ocre:~$ ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

There are two versions of the board, and the LED is not on the same pin. If it does not light, use the other one:

| Version of the board | Pin of the LED | Option for the build of the `firmware` sample |
|----------------------|----------------|-----------------------------------------------|
| [1.1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide_v1.1.html) | GPIO38 | None. This is the default |
| [1.0](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-devkitc-1/user_guide_v1.0.html) | GPIO48 | `-DEXTRA_DTC_OVERLAY_FILE=boards/overlay-esp32s3-devkitc-v1.0.overlay` |

The firmware cannot find out which one it is. This pin is also on the header of the board, so do not connect anything else there, and do not [give it to a container](../../../using/vfs/drivers/gpio.md#names-and-ports-on-zephyr) by its number.

For more than one overlay, separate them with a semicolon, as for the [storage](#storage): `"-DEXTRA_DTC_OVERLAY_FILE=boards/a.overlay;boards/b.overlay"`.

## Random numbers

The random numbers come from the hardware. Espressif [only guarantees](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/random.html) that nobody can predict them while Wi-Fi or Bluetooth is running, because the noise of the radio is their main source. For the downloads with https, this is always so, because they use Wi-Fi, and each connection reads new random numbers from the hardware.

Without the radio, there is only a second source: an oscillator inside of the chip, which is not synchronized with the processor. Zephyr leaves it on. So if your own application creates keys, do it while Wi-Fi is running.

## Storage

By default, the storage partition has 4 MB, so that it fits in all the modules with at least 8 MB of flash. If yours has more, use all of it:

| Flash | Storage | Option for the build of the `firmware` sample |
|-------|---------|-----------------------------------------------|
| 16 MB | 12 MB | `-DEXTRA_DTC_OVERLAY_FILE=boards/overlay-esp32s3-flash-16M.overlay` |
| 32 MB | 28 MB | `-DEXTRA_DTC_OVERLAY_FILE=boards/overlay-esp32s3-flash-32M.overlay` |

`merged.bin` is then as large as the flash, and takes longer to write.

The `mini` sample uses the partition of Zephyr, which has 192 KB.

## Test

To check that everything works on your board, run the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-a-real-board).

## Limitations

- For Wi-Fi, only WPA2 was tested. For WPA3, Zephyr has `CONFIG_ESP32_WIFI_ENABLE_WPA3_SAE`.
- [AOT](../../application/ZephyrConfiguration.md#aot) programs do not work with this chip, so `CONFIG_OCRE_WAMR_AOT` cannot be enabled. If an image also has the normal program, Ocre takes that one.
- When the chip starts, it writes `SHA-256 comparison failed` and `Attempting to boot anyway`. This is normal for a firmware of Zephyr without a bootloader.
- The secure boot and the flash encryption of the ESP32-S3 are not used.
