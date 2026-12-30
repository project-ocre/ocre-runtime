<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# B-U585I-IOT02A with Zephyr

The [Discovery Kit for IoT Node with STM32U5 Series](https://www.st.com/en/evaluation-tools/b-u585i-iot02a.html) is a demonstration and development board of ST with the **STM32U585AIUx** microcontroller. ST has its schematics and its data sheet on that page. Zephyr supports the board well, and has more information in its [documentation](https://docs.zephyrproject.org/latest/boards/st/b_u585i_iot02a/doc/index.html). Ocre does not support it with NuttX.

| Feature | In Ocre |
|---------|---------|
| 2 MB of internal flash | Used by the firmware |
| 64 MB of external flash | 16 MB are the [storage partition](../../../contributing/BuildSystemZephyr.md#storage-partition) of the `demo` and `firmware` samples. The `mini` sample has it in the internal flash |
| 8 MB of external RAM (PSRAM) | Used for the images and the [memory of the containers](#memory), but on this board only by the `firmware` sample. The `demo` and `mini` samples do not enable it here |
| Wi-Fi module, an EMW3080 | Not supported by Zephyr |
| Ethernet, with a [shield](#network) | In the `firmware` sample, for `ocre load URL` and for the containers |
| Two LEDs, and the user button | Used by the containers, as [`led0`, `led1`](#leds-and-button) and `sw0` |
| Random numbers from the hardware | Used for the downloads with https |

## Build

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository.

Without a shield, for development and tests that need no network:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/
```

With the ENC28J60 Ethernet shield:

```sh
west build -p always -b b_u585i_iot02a --shield enc28j60 src/samples/firmware/zephyr/
```

For the W5500 Ethernet shield of WIZnet, replace `enc28j60` with `wiznet_w5500`. [Network](#network) shows how to connect them.

These commands do not preload any image. Add the ones that you need, for example:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/ -- "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;cat"
```

The firmware can download images with https, if you choose the [certificates to trust](../../samples/firmware.md#https-with-zephyr). The random numbers for this come from the hardware.

## Flash

`west flash` uses [STM32CubeProgrammer](https://www.st.com/en/development-tools/stm32cubeprog.html) of ST for this board. It can write both flash chips with one command.

The first time, and when the images change, write everything. From the root of the repository:

```sh
west flash --hex-file build/zephyr/merged.hex
```

This writes two things:

| What | Where |
|------|-------|
| The firmware | The internal flash, which has 2 MB |
| The storage partition of 16 MB, with the [preloaded images](#build) if you chose any | The external flash, which has 64 MB |

It can take 1 to 2 minutes, depending on the size of the images. It also replaces everything that was in the storage partition: the images, the volumes and the containers. [merged.hex](../../../contributing/BuildSystemZephyr.md#mergedhex) has more information about this file and the preloaded images.

After that, to write only the firmware:

```sh
west flash
```

This leaves the storage partition as it is.

To write `merged.hex` without `west`, for example the one of the [firmware of a release](../../samples/firmware.md#the-firmware-of-a-release), use STM32CubeProgrammer directly. A part of the file is for the external flash, so first select the external loader `MX25LM51245G_STM32U585I-IOT02A`.

## Serial console

The console is the serial port of the ST-Link of the board, with a speed of 115200 baud, which is the default of Zephyr. On Linux, the board usually appears as `/dev/ttyACM0`. Check it, and open the console with `picocom`, from any directory:

```sh
ls /dev/ttyACM*
picocom -b 115200 /dev/ttyACM0
```

To exit, press Ctrl-A, and then Ctrl-X.

With the `firmware` sample, press Enter to see the prompt, and run a container:

```text
ocre:~$ ocre run hello-world
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic](../../../using/modes/monolithic.md#on-zephyr) has what is different from Linux.

### In WSL

This also works in WSL (Windows Subsystem for Linux), with a small setup. WSL does not see the USB serial devices on its own, so attach the ST-Link to it with `usbipd`.

First install `usbipd` on Windows. In PowerShell, as administrator:

```powershell
winget install usbipd
```

List the USB devices, also in PowerShell, and look for ST-Link or STMicroelectronics:

```powershell
usbipd list
```

Attach this device to WSL, with its bus ID from the list:

```powershell
usbipd attach --busid <BUS_ID> --wsl
```

For example:

```powershell
usbipd attach --busid 1-4 --wsl
```

Then check it in WSL:

```sh
ls /dev/ttyACM*
```

You should now see the device, and can use `picocom` as on Linux:

```text
/dev/ttyACM0
```

## Network

The Wi-Fi module of the board is not supported by Zephyr. For a network, you must use an Ethernet shield, and build the firmware [for it](#build). These two are supported:

| Shield | Name in the build | Pin for its interrupt | More information |
|--------|-------------------|-----------------------|------------------|
| ENC28J60, of Microchip | `enc28j60` | PC1, which is D8 on CN13 | [Data sheet](https://ww1.microchip.com/downloads/en/DeviceDoc/39662e.pdf), [driver of Zephyr](https://docs.zephyrproject.org/latest/hardware/peripherals/ethernet.html#microchip-enc28j60) |
| W5500, of WIZnet | `wiznet_w5500` | PD15, which is D2 on CN14 | [Data sheet](https://docs.wiznet.io/Product/iEthernet/W5500/Datasheet), [driver of Zephyr](https://docs.zephyrproject.org/latest/hardware/peripherals/ethernet.html#wiznet-w5500) |

The [firmware of a release](../../samples/firmware.md#the-firmware-of-a-release) is built without a shield, so it has no network on this board.

### Connect the shield

Both shields use SPI1, which is the SPI bus 1 of the microcontroller. It is the only interface that Ocre supports for them. They use the same pins, except for the interrupt:

| Pin of the shield | Function | Name of the pin on the board | Pin of the STM32U5 | Connector |
|-------------------|----------|------------------------------|--------------------|-----------|
| CS | SPI1_NSS, the chip select | PWM/CS/D10 | PE12 | CN13 |
| CLK | SPI1_SCK, the clock | SCK/D13 | PE13 | CN13 |
| MISO, or SO | SPI1_MISO, the data to the board | MISO/D12 | PE14 | CN13 |
| MOSI, or SI | SPI1_MOSI, the data from the board | PWM/MOSI/D11 | PE15 | CN13 |
| INT, of the ENC28J60 | Interrupt | D8 | PC1 | CN13 |
| INT, of the W5500 | Interrupt | D2 | PD15 | CN14 |
| GND | Ground | GND | - | CN13 |
| 5V | Power (VCC) | 5V | - | CN17 |

Any other GND pin and 5V pin of the board work too.

The [user manual](https://www.st.com/resource/en/user_manual/um2839-discovery-kit-for-iot-node-with-stm32u5-series-stmicroelectronics.pdf) of the board has more details about the connectors.

### Check the connection

The board gets an IPv4 address on its own, with DHCP. To see it, type in the console:

```text
ocre:~$ net iface
```

The output is long. For the interface `eth0`, it has lines like these when the cable is connected, with your address:

```text
Status    : oper=UP, admin=UP, carrier=ON
IPv4 unicast addresses (max 1):
    192.168.18.17/255.255.255.0 DHCP preferred
```

The device of this interface is `ethernet@0` with the ENC28J60, and `eth-w5500@0` with the W5500.

Then `ocre load` can download images, as the [firmware](../../samples/firmware.md) sample explains. To use the shell with the network, and not only with the serial port, start the [SSH server](../../../using/RemoteShell.md#zephyr).

## Memory

The chip has 768 KB of internal RAM, and the board has 8 MB of external RAM, which are slower. In the `firmware` sample, they are used like this:

| Memory | What is there |
|--------|---------------|
| External RAM | The images that are loaded, the linear memory of the containers, the other data of the runtime engine for them, and their logs |
| Internal RAM | The firmware, the network, the lists and settings of Ocre, and the stacks, with 8 KB for each container that runs and for each `ocre` command that runs at the same time |

So there is a lot of room for the memory of the containers, and **the internal RAM limits how many of them can run at the same time**. `CONFIG_HEAP_MEM_POOL_SIZE` reserves 128 KB of it for the stacks. On the [Pico Plus 2 W](pico_plus2_w.md#memory), the same size was enough for 13 containers of a small test program. After this, more than 500 KB of the internal RAM are left for everything else, so there is room for a larger value.

The `mini` and `demo` samples do not enable the external RAM on this board. With them, everything is in the internal RAM.

[Memory](../../application/ZephyrConfiguration.md#memory) explains how much a container needs, and how to measure it.

## LEDs and button

For a container, the two LEDs and the button of the board are [pins](../../../using/vfs/drivers/gpio.md) with a name:

| Name | What it is | Pin of the STM32U5 |
|------|------------|--------------------|
| `led0` | The green LED, LD7 | PH7 |
| `led1` | The red LED, LD6 | PH6 |
| `sw0` | The user button | PC13 |

Build the [example](../../../using/vfs/drivers/gpio.md#blink), and run it:

```text
ocre:~$ ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

There is also an example for [a button](../../../using/vfs/drivers/gpio.md#a-button).

## AOT

A program can be compiled to native code before it is used, as [AOT images](../../../containers/WritingContainers.md#aot-images) explains. For this board, use [wamrc](https://github.com/bytecodealliance/wasm-micro-runtime/tree/main/wamr-compiler), the compiler of the runtime engine, with these options. Run it in the directory of the `.wasm` file:

```sh
wamrc --cpu=cortex-m33 --target=thumbv8m.main --target-abi=eabihf -o hello.aot hello.wasm
```

Then make an image of both, and [load it](../../../using/Images.md#to-a-device). This board takes the compiled program. Another board with an Arm Cortex-M33 also takes it if its firmware has `CONFIG_OCRE_WAMR_AOT=y`, such as our firmware for the Pico Plus 2 W, and then it needs the options below too. All the others take the normal one:

```sh
ocre-image build -t hello:1.0 -o hello.tar \
    --platform wasip1/wasm \
    --platform wasip1/arm/v8m=hello.aot \
    hello.wasm
```

Build `wamrc` in the `wasm-micro-runtime` submodule of the repository, and not in a separate clone, so that the versions match.

The firmware needs these options:

| Option | Why |
|--------|-----|
| `CONFIG_FPU=y` | The command above uses the hard-float ABI, so the floating point unit has to be enabled |
| `CONFIG_ARM_MPU=n` | The memory protection unit can prevent that AOT images run from the external memory. Disable it, or configure it |
| `CONFIG_OCRE_WAMR_AOT=y` | Enables AOT images in Ocre |

The `firmware` sample already has all three for this board.

## Size of the samples

| Sample | Flash | RAM |
|--------|-------|-----|
| `mini` | About 277 KB | About 84 KB |
| `demo` | About 312 KB | About 89 KB |
| `firmware`, with https and the [certificates of a release](../../samples/firmware.md#the-firmware-of-a-release) | About 788 KB | About 151 KB |

This is the static memory. [How much is needed](../../application/ZephyrConfiguration.md#how-much-is-needed) explains what else is necessary.

## Test

To check that everything works on your board, run the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-a-real-board). Its example with a network is for this board.

## Limitations

- There is no Wi-Fi, because Zephyr does not support the module of the board.
- Without an Ethernet shield, the firmware has no network. Then only preloaded images can be used.
