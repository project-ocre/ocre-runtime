<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# NuttX board: `pimoroni-pico-plus-2-w`

The [Pimoroni Pico Plus 2 W](https://shop.pimoroni.com/products/pimoroni-pico-plus-2-w) is a small board with the Raspberry Pi **RP2350B** microcontroller and Wi-Fi. More information can be found in the [NuttX documentation](https://nuttx.apache.org/docs/latest/platforms/arm/rp23xx/boards/pimoroni-pico-plus-2-w/index.html). Ocre also supports it [with Zephyr](../zephyr/pico_plus2.md).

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

Use the [tools for NuttX](../../GetStartedNuttx.md#tools). From the root of the repository, with the images that you need:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world pimoroni-pico-plus-2-w
```

The result is in `build/firmware`. The firmware needs about 710 KB of flash, without the images.

The [mini](../../samples/mini.md#nuttx) and [demo](../../samples/demo.md#nuttx) samples are built in the same way, each with its own script, such as `src/samples/mini/nuttx/build.sh pimoroni-pico-plus-2-w`. They were only built for this board, not run on it.

It has the firmware of the Wi-Fi chip, a CYW43439 of Infineon. The build downloads it from [cyw43-driver](https://github.com/georgerobotics/cyw43-driver), in the same version as for Zephyr. This is binary code with [its own license](../../../src/samples/firmware/zephyr/cyw43439/LICENCE.cypress), which allows to distribute it for this chip. If you give your firmware to others, also give them [all its licenses](../../Sbom.md#the-licenses-for-the-users-of-a-firmware), or at least `build/firmware/LICENCE.cypress`.

## Flash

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

To remove everything from it, type this in the [console](#serial-console), and reset the board:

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
nsh> ocre run hello-world.wasm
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

Then download an image, and run it:

```
nsh> ocre pull http://192.168.1.2:8000/hello-world.wasm
nsh> ocre run hello-world.wasm
```

For this example, start a web server on your computer, in a directory with the image:

```sh
python3 -m http.server 8000
```

You can also use the shell over the network, with [SSH](../../programs/nuttx.md#ssh).

## Memory

The board has two kinds of RAM. The external one is much larger, but slower:

| Memory | What is there |
|--------|---------------|
| External RAM | The heap of the programs: everything of `ocred` and of the containers, such as the images that are loaded, the linear memory, the logs, and also the stacks |
| Internal RAM | NuttX with its drivers, the network and the Wi-Fi |

`CONFIG_RP23XX_PSRAM_HEAP_USER` in the file of the board does this. With our small test program, which has 128 KB of linear memory, each container used 252 KB of the external RAM. While three of them ran, 360 KB of the internal RAM were free.

NuttX can also use both together as one heap, with `CONFIG_RP23XX_PSRAM_HEAP_SINGLE` and `CONFIG_MM_REGIONS=2`, and without `CONFIG_MM_KERNEL_HEAP`. Then the first containers can be in the internal RAM, which is faster: a test that writes 5000 lines took 2.4 instead of 3.2 seconds. But NuttX decides where each one is, and the containers and the network take the internal RAM from each other.

How much a container needs depends on its image. To reduce it, check [Writing containers](../../WritingContainers.md#memory). The command `free` shows both heaps: `Umem` is the external RAM, and `Kmem` the internal one.

## LED and button

For a container, they are [pins](../../vfs/drivers/gpio.md) with the names `led0` and `sw0`. Build the [example](../../vfs/drivers/gpio.md#blink), and run it:

```
nsh> ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink.wasm
```

The LED is on a pin of the Wi-Fi chip, and not of the microcontroller. It does not need a network, but the chip needs its firmware. If `wlan0` was not up before, `ocre run` waits for this the first time, about half a second. After that, the chip keeps running, also after `ifdown wlan0`. While the shell looks for networks with `wapi scan`, the LED can only change at the end.

## Test

To check that everything works on your board, run the [end-to-end tests](../../tests/SystemTests.md#on-a-real-board).

## Limitations

- After each reset, the clock starts in the past. `date` shows and changes it.
- Containers with [AOT](../../WritingContainers.md#aot-images) images were not tested on this board.
