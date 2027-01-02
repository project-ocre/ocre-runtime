<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Pico Plus 2 W with NuttX

The [Pimoroni Pico Plus 2 W](https://shop.pimoroni.com/products/pimoroni-pico-plus-2-w) is a small board with the Raspberry Pi **RP2350B** microcontroller and Wi-Fi. More information can be found in the [NuttX documentation](https://nuttx.apache.org/docs/latest/platforms/arm/rp23xx/boards/pimoroni-pico-plus-2-w/index.html). Ocre also supports it [with Zephyr](../zephyr/pico_plus2_w.md).

| Feature | In Ocre |
|---------|---------|
| Two Arm Cortex-M33 cores | One is used |
| Two RISC-V Hazard3 cores, instead of the Arm ones | Not supported |
| 16 MB of flash | 4 MB for the firmware, and 12 MB for the images, volumes and containers, with littlefs in `/data` |
| 520 KB of internal RAM | Used by NuttX |
| 8 MB of external RAM (PSRAM) | Used by the programs of NuttX, and by the [containers](#memory) |
| Wi-Fi | For `ocre pull` and for the containers |
| Bluetooth | Not supported by NuttX |
| LED, and the BOOT button | Used by the containers, as [`led0` and `sw0`](#led-and-button) |

## Build

Use the [tools for NuttX](../../Nuttx.md#tools). From the root of the repository, with the images that you need:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world pimoroni-pico-plus-2-w
```

The result is in `build/firmware`. The firmware needs about 1160 KB of flash, without the images and without trusted certificates. About 150 KB of this are for [https](../../application/NuttxConfiguration.md#downloads-with-https), and about 180 KB for [SSH](../../application/NuttxConfiguration.md#ssh).

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built in the same way, each with its own script, such as `src/samples/mini/nuttx/build.sh pimoroni-pico-plus-2-w`. They were only built for this board, not run on it.

It has the firmware of the Wi-Fi chip, a CYW43439 of Infineon. The build downloads it from [cyw43-driver](https://github.com/georgerobotics/cyw43-driver), in the same version as for Zephyr. This is binary code with [its own license](../../../../src/samples/firmware/zephyr/cyw43439/LICENCE.cypress), which allows to distribute it for this chip. If you give your firmware to others, also give them [all its licenses](../../../contributing/Sbom.md#the-licenses-for-the-users-of-a-firmware), or at least `build/firmware/LICENCE.cypress`.

## Flash

**If the board had [our firmware with Zephyr](../zephyr/pico_plus2_w.md) before,** its files are lost, so copy what you need first. Both systems use the same part of the flash for their files, but not from the same address. After you flash NuttX, [remove everything](#remove-all-files) from this part.

### With USB

1. Hold the BOOT button while you connect the board to the computer. It appears as a USB disk.
2. Copy `build/firmware/nuttx.uf2` to it.

### With a debug probe

Connect a probe, such as the [Raspberry Pi Debug Probe](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html), to the debug connector of the board, and install [probe-rs](https://probe.rs):

```sh
probe-rs download --chip RP235x --binary-format hex build/firmware/nuttx.hex
probe-rs reset --chip RP235x
```

Both ways only write the firmware, which takes less than a minute. The images, volumes and containers in `/data` stay. The first time, NuttX formats this part of the flash.

### Remove all files

This removes the images, volumes and containers. Type it in the [console](#serial-console), and reset the board:

```
nsh> pkill -15 ocred
nsh> umount /data
nsh> mount -t littlefs -o forceformat /dev/rpflash /data
```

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

The name of the device can be different on your computer. Press Enter to see the prompt, and run a container. `ocred` is already running:

```
nsh> ocre run hello-world
```

## Wi-Fi

Connect to your network. The chip only supports 2.4 GHz:

```
nsh> ifup wlan0
nsh> wapi psk wlan0 "PASSWORD" 3 2
nsh> wapi essid wlan0 "NETWORK" 1
nsh> renew wlan0
```

`3 2` is WPA2 with CCMP. `wapi help` shows the other values, and `wapi scan wlan0` the networks. The last command gets an address with DHCP, and `ifconfig` shows it. If it fails, the board is not connected yet: repeat the last two commands. The password is visible in the console. It is not saved, so connect again after each reset.

To use the shell over the network, and not only with the serial port, use [SSH](../../../using/RemoteShell.md#nuttx). The server is already in the firmware.

### Download from a registry

Almost all registries, such as `ghcr.io` of GitHub, only have [https](../../samples/firmware.md#https-with-nuttx). The firmware needs the certificates of the authorities that you trust, so choose them when you build it. The [firmware of a release](../../samples/firmware.md#the-firmware-of-a-release) already has them. These two are the ones for `ghcr.io`: the first one for the server with the programs, and the second one for the registry itself. They can change, and then the message has the name of the server. [This table](../../samples/firmware.md#the-firmware-of-a-release) has the ones of other registries. The Devcontainer already has the files of these two:

```sh
src/samples/firmware/nuttx/build.sh -t /etc/ssl/certs/ISRG_Root_X1.pem -t /etc/ssl/certs/Sectigo_Public_Server_Authentication_Root_R46.pem pimoroni-pico-plus-2-w
```

After you flash it and connect to the network:

```
nsh> ocre pull ghcr.io/project-ocre/samples/hello-world:0.9
nsh> ocre run --rm ghcr.io/project-ocre/samples/hello-world:0.9
```

### Load a file

An [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built can also come from your computer:

```
nsh> ocre load http://192.168.1.2:8000/hello.tar
nsh> ocre run hello:1.0
```

For this example, start a web server on your computer, in the directory of `hello.tar`:

```sh
python3 -m http.server 8000
```

## Memory

The board has two kinds of RAM. The external one is much larger, but slower:

| Memory | What is there |
|--------|---------------|
| External RAM | The heap of the programs: everything of `ocred` and of the containers, such as the images that are loaded, the linear memory, the logs, and also the stacks |
| Internal RAM | NuttX with its drivers, the network and the Wi-Fi |

`CONFIG_RP23XX_PSRAM_HEAP_USER` in the file of the board does this. With our small test program, which has 128 KB of linear memory, each container used 252 KB of the external RAM. While three of them ran, 360 KB of the internal RAM were free.

NuttX can also use both together as one heap, with `CONFIG_RP23XX_PSRAM_HEAP_SINGLE` and `CONFIG_MM_REGIONS=2`, and without `CONFIG_MM_KERNEL_HEAP`. Then the first containers can be in the internal RAM, which is faster: a test that writes 5000 lines took 2.4 instead of 3.2 seconds. But NuttX decides where each one is, and the containers and the network take the internal RAM from each other.

How much a container needs depends on its image. To reduce it, check [Writing containers](../../../containers/WritingContainers.md#memory). The command `free` shows both heaps: `Umem` is the external RAM, and `Kmem` the internal one.

[Flash and memory](../../FlashAndMemory.md) has what the firmware itself needs, for all the samples.

## LED and button

For a container, they are [pins](../../../using/vfs/drivers/gpio.md) with the names `led0` and `sw0`. Build the [example](../../../using/vfs/drivers/gpio.md#blink), and run it:

```
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

The LED is on a pin of the Wi-Fi chip, and not of the microcontroller. It does not need a network, but the chip needs its firmware. If `wlan0` was not up before, `ocre run` waits for this the first time, about half a second. After that, the chip keeps running, also after `ifdown wlan0`. While the shell looks for networks with `wapi scan`, the LED can only change at the end.

### Other pins

A container can also use the pins of the headers that nothing else on the board needs: 2 to 22, 26 to 28, 30 to 44, and 46. They have no [name](../../../using/vfs/drivers/gpio.md#names), so use the number. For example, with another LED on the pin 4:

```
nsh> ocre run --rm -D /dev/led=gpio,port=gpio0,pin=4,out -D /dev/tick=timer,every=500 blink:1.0
```

On the first versions of the microcontroller, `pull=down` does not work: after the pin was high once, it does not become low again. This is an [error of the chip](https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf), RP2350-E9. Use `pull=up`, and connect a button to the ground with `low`. Or connect a resistor of 8.2 kΩ or less between the pin and the ground.

## Test

To check that everything works on your board, run the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-a-real-board).

## Your own application

The file `src/samples/firmware/nuttx/boards/pimoroni-pico-plus-2-w.conf` has what this board needs: the external RAM, the flash for the storage, the random numbers and the stacks of the containers. Add these options to the configuration of your [application](../../application/CustomNuttxApplication.md). The ones that start with `CONFIG_OCRE_FIRMWARE` are only for our sample, so mount the storage yourself. The stacks of the shell are not in this file, but in `src/samples/firmware/nuttx/prj.conf`. [Set them too](../../application/NuttxConfiguration.md#stacks), to at least 8192.

For Wi-Fi, NuttX also needs the firmware of the Wi-Fi chip, in the file of `CONFIG_CYW43439_FIRMWARE_BIN_PATH`. The script `pimoroni-pico-plus-2-w.sh` next to it shows how to make this file.

## Limitations

- After each reset, the clock starts in the past. `date` shows and changes it.
- Containers with [AOT](../../../containers/WritingContainers.md#aot-images) images were not tested on this board.
