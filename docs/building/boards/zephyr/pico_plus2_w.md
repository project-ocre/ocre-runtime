<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Pico Plus 2 W with Zephyr

The [Pimoroni Pico Plus 2 W](https://shop.pimoroni.com/products/pimoroni-pico-plus-2-w) is a small board with the Raspberry Pi **RP2350B** microcontroller and Wi-Fi. Ocre also supports it [with NuttX](../nuttx/pico_plus2_w.md).

| Feature | In Ocre |
|---------|---------|
| Two Arm Cortex-M33 cores | One is used |
| Two RISC-V Hazard3 cores, instead of the Arm ones | Not supported |
| 16 MB of flash | 4160 KB for the firmware, and 8 MB for the [storage partition](../../Zephyr.md#storage-partition) |
| 520 KB of internal RAM | Used by the firmware, and for the stacks of the [containers](#memory) |
| 8 MB of external RAM (PSRAM) | Used for the images and the memory of the containers |
| Wi-Fi | In the `firmware` sample, for `ocre pull` and for the containers |
| Bluetooth | Not used |
| LED, and the BOOT button | Used by the containers, as [`led0`](#led) and `sw0` |

The Pico Plus 2, without W, is not supported, because it has no network.

## Prepare the workspace

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. This board needs two things that are not in Zephyr 4.5.1:

- The board itself, and the driver of the external RAM. `west.yml` uses a branch of Zephyr that [has both](../../../contributing/ChangesInZephyr.md).
- The firmware of the Wi-Fi chip, which is a CYW43439 of Infineon. `west update` downloads it from [cyw43-driver](https://github.com/georgerobotics/cyw43-driver).

If Zephyr does not find the board, run `west update` again.

The firmware of the Wi-Fi chip is binary code of Infineon, with [its own license](../../../../src/samples/firmware/zephyr/cyw43439/LICENCE.cypress). It allows to distribute it "solely for use in connection with Cypress integrated circuit products", such as this chip. If you give your firmware to others, add [all its licenses](../../../contributing/Sbom.md#the-licenses-for-the-users-of-a-firmware), or at least this file. The build copies it to `build/LICENCE.cypress`.

## Build

Build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with the images that you need:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- -DCONFIG_OCRE_MERGE_HEX=y "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;cat"
```

`CONFIG_OCRE_MERGE_HEX` puts the images in `build/zephyr/merged.hex`, together with the firmware. The samples do not enable it for this board. You can also start without images, and download them with Wi-Fi.

The [mini](../../samples/mini.md) sample does not need it, because its image is in the firmware.

## Flash

**If the board had [our firmware with NuttX](../nuttx/pico_plus2_w.md) before,** its files are lost, so copy what you need first. Both systems use the same part of the flash for their files, but not from the same address. Zephyr can also find a rest of older files there, and then images and volumes can be damaged. So flash Zephyr [with a debug probe](#with-a-debug-probe) this time, and write `merged.hex`, which replaces the whole storage. With USB, this is not possible yet.

### With a debug probe

This is the only way to write preloaded images. Connect a probe, such as the [Raspberry Pi Debug Probe](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html), to the debug connector of the board, and install [probe-rs](https://probe.rs).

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

This only writes the firmware. The images can come later, with [Wi-Fi](#wi-fi):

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

The channels and the power of the radio depend on the country. The default of Zephyr is Australia. Choose yours in the build, for example with `-DCONFIG_WHD_WIFI_COUNTRY=\"WHD_COUNTRY_GERMANY\"`. The names are in `whd_types.h` of `hal_infineon`.

To use the shell with the network, and not only with the serial port, start the [SSH server](../../../using/RemoteShell.md#zephyr).

### Download from a registry

Almost all registries, such as `ghcr.io` of GitHub, only have [https](../../samples/firmware.md#https-with-zephyr). The firmware needs the certificates of the authorities that you trust, so choose them when you build it. The [firmware of a release](../../samples/firmware.md#the-firmware-of-a-release) already has them. These two are the ones for `ghcr.io`: the first one for the server with the programs, and the second one for the registry itself. They can change, and then the message has the name of the server. [This table](../../samples/firmware.md#the-firmware-of-a-release) has the ones of other registries. The Devcontainer already has the files of these two:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- "-DOCRE_HTTPS_CA_FILES=/etc/ssl/certs/ISRG_Root_X1.pem;/etc/ssl/certs/Sectigo_Public_Server_Authentication_Root_R46.pem"
```

After you flash it and connect to the network:

```
ocre:~$ ocre pull ghcr.io/project-ocre/samples/hello-world:0.9
ocre:~$ ocre run --rm ghcr.io/project-ocre/samples/hello-world:0.9
```

It takes less than a second to connect to each server. `ghcr.io` has two: one for the list of what is in the image, and one for the program. Other registries have a third one, which gives the permission to read it. The download of 150 KB takes about 9 seconds. The [memory](#memory) for it is in the internal RAM.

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
CONFIG_FILE_SYSTEM_INIT_PRIORITY=85
```

The last one mounts the storage before Zephyr looks for the passwords in it. With the default, they are lost after each reset.

Then add the network once, and connect with a shorter command after a reset:

```
ocre:~$ wifi cred add -s "NETWORK" -k 1 -p "PASSWORD"
ocre:~$ wifi cred auto_connect
```

The password is in the flash without encryption. Everybody with the board can read it. `wifi cred delete` does not remove it from the file, so use `fs rm /lfs/settings` and reset the board. This file also has the keys of the [SSH server](../../../using/RemoteShell.md#zephyr): create and save them again, and your computer then warns that the key of the board has changed. Before you give the board to somebody else, write a complete `merged.hex`, which replaces the whole storage.

## Memory

The board has two kinds of RAM. The external one is much larger, but slower:

| Memory | What is there |
|--------|---------------|
| External RAM | The images that are loaded, the linear memory of the containers, the other data of the runtime engine for them, and their logs |
| Internal RAM | The firmware, the network, the lists and settings of Ocre, and the stacks, with 8 KB for each container that runs and for each `ocre` command that runs at the same time |

So there is a lot of room for the memory of the containers, and **the internal RAM limits how many of them can run at the same time**. In the `firmware` sample, `CONFIG_HEAP_MEM_POOL_SIZE` reserves 128 KB of it for the stacks. This was enough for 13 containers of a small test program, and for 11 while a user of SSH had a second shell. Another one then fails with `Failed to create the thread of the container`, and the others continue to run. Containers that open many files or connections can reach [other limits](../../application/ZephyrConfiguration.md#limits) before.

About 144 KB of the internal RAM are left for everything else. A download with https needs about 60 KB of them, and it also works while 13 containers run.

[Memory](../../application/ZephyrConfiguration.md#memory) explains how much a container needs, and how to measure it.

[Flash and memory](../../FlashAndMemory.md) has what the firmware itself needs, for all the samples.

## LED

The LED of the board is on a pin of the Wi-Fi chip, and not of the microcontroller. For a container, it is a [pin](../../../using/vfs/drivers/gpio.md) like others, with the name `led0`. Build the [example](../../../using/vfs/drivers/gpio.md#blink), and run it:

```
ocre:~$ ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

This needs Wi-Fi in the firmware, but no connection to a network. It is only an output.

The other pins are in the port `gpio0`, for example `port=gpio0,pin=4`. On the first versions of the microcontroller, [`pull=down` does not work](../nuttx/pico_plus2_w.md#other-pins).

## Test

To check that everything works on your board, run the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-a-real-board).

## Your own application

The samples have what this board needs in their directory `boards`. Copy it to your [application](../../application/CustomZephyrApplication.md):

- The partition for the storage, and `&rng`, in the overlay. The microcontroller has a generator of random numbers, but the board does not enable it.
- For Wi-Fi, the options in the `.conf` file. Also copy the directory `cyw43439` of the `firmware` sample, and the part of its `CMakeLists.txt` that uses it.

Ocre enables the external RAM on its own.

If your workspace does not use the `west.yml` of Ocre, also add `hal_infineon`, and the project `cyw43-driver` from there. If it is in another directory, set the CMake variable `CYW43_DRIVER_DIR`.

Without `CONFIG_AIROC_WIFI_CUSTOM`, Zephyr uses the firmware of `west blobs fetch hal_infineon`. It is newer, but its [license](https://github.com/zephyrproject-rtos/hal_infineon/blob/eae914ed1ad0b54af28191d13da9b8e98fb5cb2b/zephyr/blobs/license.txt) only allows to distribute it "when installed onto a Cypress hardware product". So you cannot publish a file with your firmware.

## Limitations

- Containers with [AOT](../../application/ZephyrConfiguration.md#aot) images were not tested on this board.
