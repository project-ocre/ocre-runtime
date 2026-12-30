<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# gpio

A directory that is a pin of the board. Use it for a LED, a button, a relay, or anything else that is only on or off. It has one or two files:

| File | Exists | What it is |
|------|--------|------------|
| `PATH/value` | Always | The level now, as text: `0` or `1`. With the option `out`, writing to it changes the level |
| `PATH/edge` | Only with the option `edge` | A read waits until the level changes |

So a program that waits for a button and also wants to know if it is pressed now, only needs one `-D`.

It works on Linux, NuttX and Zephyr. The image does not have to know which system it is, but the option `-D` can be [different](#differences-between-the-systems). <!-- only: nuttx, zephyr -->

**Experimental:** these files can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this directory is [`pin`](../protocols/pin.md).

## Options

```
-D PATH=gpio,name=NAME[,low][,pull=up|,pull=down][,out|,edge=rising|,edge=falling|,edge=both]
-D PATH=gpio,port=LABEL,pin=N[,low][,pull=up|,pull=down][,out|,edge=rising|,edge=falling|,edge=both]
```

| Option         | What it does |
|----------------|--------------|
| `name=NAME`    | The [name that the board gives to the pin](#names), such as `GPIO17`<!-- only: nuttx, zephyr --> on Linux, or `led0` in a firmware<!-- end --> |
| `port=LABEL`   | Without `name`: the chip that has the pin, such as [`gpiochip0`](#names-and-ports-on-linux).<!-- only: nuttx, zephyr --> On Zephyr, the label of the port in the devicetree, such as `gpio0` or `gpioa`. On NuttX, always [`gpio0`](#names-and-ports-on-nuttx).<!-- end --> Needed |
| `pin=N`        | Without `name`: the number of the pin in this port, from 0. Needed |
| `low`          | The pin is active when it is low. Then `1` means low, and `0` means high.<!-- only: nuttx, zephyr --> With `name`, only on Linux<!-- end --> |
| `pull=up`, `pull=down` | Enables the resistor of the pin.<!-- only: nuttx, zephyr --> With `name`, only on Linux<!-- end --> |
| `out`          | The pin is an output. Without it, it is an input |
| `edge=rising`  | Only for an input: there is also the file `edge`, where a read waits until the level changes from `0` to `1` |
| `edge=falling` | The same, from `1` to `0` |
| `edge=both`    | The same, for both |

The options decide what the container can do with the pin. The container cannot change them.

### Names

`name` is the name of a pin of the board, which the system knows.

<!-- only: nuttx, zephyr -->

These are the ones of the [firmware](../../../building/samples/firmware.md) sample, without more options:

| Board | LED | Button | With NuttX | With Zephyr |
|-------|-----|--------|------------|-------------|
| Pico Plus 2 W | `led0`, which is on the Wi-Fi chip | `sw0` | [Yes](../../../building/boards/nuttx/pico_plus2_w.md#led-and-button) | [Yes](../../../building/boards/zephyr/pico_plus2_w.md#led) |
| ESP32-S3-DevKitC-1 | `led0`, which can have any color. Here, it is white | `sw0` | [Yes](../../../building/boards/nuttx/esp32s3_devkitc.md#led-and-button) | [Yes](../../../building/boards/zephyr/esp32s3_devkitc.md#led) |
| B-U585I-IOT02A | `led0`, `led1` | `sw0` | No | [Yes](../../../building/boards/zephyr/b_u585i_iot02a.md#leds-and-button) |
| Simulator and QEMU | `led0`, which nobody can see | `sw0`, which is connected to `led0` | [Yes](../../../building/boards/nuttx/simulator.md#led-and-button) | Only `led0`, in the [simulator](../../../building/boards/zephyr/simulator.md#led-and-button) and in [QEMU](../../../building/boards/zephyr/qemu.md#led-and-button) |

`1` means that the LED is on, or that the button is pressed, and the same command works on every board.

<!-- end -->

### Names and ports on Linux

Each GPIO chip is a device, such as `/dev/gpiochip0`. These commands of the package `gpiod`, or `libgpiod-utils` in Fedora, show the chips, and the pins of all of them:

```sh
gpiodetect
gpioinfo
```

- **`port`** is the name of the device, `gpiochip0`, or the label of the chip, which `gpiodetect` shows in brackets. The number of the device can change, for example after an update of the kernel or when a USB adapter is there. The label does not. If two chips have the same label, only the name of the device is possible.
- **`name`** is the name of the line, if the board gives one. For example, the pin 17 of a Raspberry Pi is `GPIO17`. Ocre looks for it in all the chips. If more than one pin has this name, use `port` and `pin`.

The name only says which pin it is. So if it is active when it is low, or needs a resistor, add `low` or `pull`.<!-- only: nuttx, zephyr --> In a firmware, the board says this, and these options are not possible with `name`.<!-- end -->

The user of Ocre has to be able to read and write the device of the chip. Raspberry Pi OS has a group for this: `sudo usermod -aG gpio $USER`. For the [daemon](../../modes/daemon.md), this is the user of the daemon. If your system has no such group, [create it](../../Packages.md#security-of-the-daemon).

This needs Linux 5.10 or newer. A pin that the kernel or another program already uses cannot be used, and the reason has the name of whoever has it. For example, the LED of the board belongs to a driver of the kernel.

<!-- only: nuttx, zephyr -->

### Names and ports on NuttX

NuttX has a device for each pin. The board or the application registers it, and `ls /dev` shows the ones that exist.

- **`name=NAME`** is the device `/dev/NAME`. Its level is what the container sees, so if the pin is active when it is low, the functions of this device have to invert it. They also choose the resistor. So with `name`, the options `low` and `pull` are not possible.
- **`port=gpio0,pin=N`** is the device `/dev/gpioN`, which is what NuttX calls a pin without a name. There is only this port. The number is the one that the board has chosen for the device, and it can be another one than the number of the pin of the chip.

NuttX itself registers some pins of the boards as `gpio0`, `gpio1` and so on, only as examples. It sets the ones that are outputs to low when it starts. Which ones they are, is in its documentation of the board. For your own pins, use `gpio_pin_register_byname()` or `gpio_pin_register()` of NuttX, as in [pins.c](../../../../src/samples/firmware/nuttx/app/pins.c).

The one who registers a pin also chooses its type, and many pins cannot be changed. If the type does not fit, the container is not created: `out` needs an output, and `edge` an interrupt for this edge. The pins of an I/O expander, which `gpio_lower_half()` registers, can be changed. `pull` needs a pin that can be changed too. Together with `edge`, it also needs the method `go_setpull`. An output with `low` needs the method `go_setoutput`, or it is active for a moment before it becomes `0`. Both methods are in [our corrections for NuttX](../../../contributing/BuildSystemNuttx.md), and `gpio_lower_half()` has them.

Each open file `edge` of a pin needs one of `CONFIG_DEV_GPIO_NPOLLWAITERS`, and there has to be one more. The default of NuttX is only 1. The firmware sample has 8. If there are too few, the log of Ocre says it once, and the pin looks as if it did not change.

### Names and ports on Zephyr

`name` is one of the usual aliases of the devicetree: `led0` to `led15`, and `sw0` to `sw15`, which are the buttons. Which ones exist depends on the board. Look for `aliases` in `build/zephyr/zephyr.dts`.

On the Pico Plus 2 W and the ESP32-S3-DevKitC-1, the LED is not connected to a pin of the microcontroller. Another driver of Zephyr makes it look like one, so it can only be an output.

**On the ESP32-S3-DevKitC-1, never give the pin of the LED to a container by its number.** It is GPIO38, which is `port=gpio1,pin=6`, or GPIO48 on the version 1.0 of the board, which is `port=gpio1,pin=16`. Ocre does not know that this is the pin behind `led0`, so it does not refuse it. The LED then does not change anymore until the board is reset.

The devicetree also says if the pin is active when it is low, and if it needs a resistor. So with `name`, the options `low` and `pull` are not possible.

A LED that gets its color as data, such as a WS2812, is a strip of LEDs for Zephyr, and not a pin. Ocre has a GPIO port for this, so that it can have a name: `ocre,led-strip-gpio`. To use it on another board, copy the nodes from the [overlay of the ESP32-S3](../../../../src/samples/firmware/zephyr/boards/esp32s3_devkitc_esp32s3_procpu.overlay). Its [binding](../../../../zephyr/dts/bindings/gpio/ocre,led-strip-gpio.yaml) explains the properties, such as the brightness.

To find the labels of the ports for the option `port`, look for `gpio-controller` in the same file, after building the firmware.

<!-- end -->

### When the pin is configured

The pin is configured when the container is created, and not when the file is opened. An output is then `0`.

With the [daemon](../../modes/daemon.md) and [daemonless](../../modes/daemonless.md) programs of Linux, this happens again each time that the container starts. When it ends, the kernel gets the pin back, and the driver of the chip decides about the level: some keep it, and others make the pin an input. If something could be damaged, connect a resistor that gives the pin a safe level.

When the container is removed on NuttX or Zephyr, the pin keeps its level, so that nothing happens to what is connected to it. <!-- only: nuttx, zephyr -->

### One container for each pin

A pin belongs to one container, from when it is created until it is removed, also while it is stopped. No other container can have it, also not with the same options. A second `-D` for the same pin in the same container is not possible either: one is enough, because the directory has both files.

Otherwise, the container is not created, and the reason is `A container already has ...`, with the pin. To give the pin to another container, remove the first one. With `ocre run --rm`, a container is removed when it ends.

It does not matter if the pin is given by its `name`, or by its `port` and number.<!-- only: zephyr --> But this is not so for a LED on Zephyr that [another driver](#names-and-ports-on-zephyr) controls.<!-- end -->

**On Linux, a container that is stopped only has its pin for the containers of the same [working directory](../../../how-it-works/StateInformation.md),** such as the ones of the same daemon, or of the same user with daemonless. While it is stopped, the ones of another directory, and other programs, can take the pin. Then the container does not start until the pin is free. While it runs, the kernel gives the pin to nobody else.

<!-- only: nuttx, zephyr -->

On NuttX, Ocre only knows the devices. If two of them are the same pin of the chip, such as `led0` and one of the `gpio0`, `gpio1` and so on, Ocre does not see it. Do not use both.

<!-- end -->

## Functions

`PATH` itself is a directory. `ls` and `readdir()` show its files. A later version of Ocre can have more of them, so ignore the ones that you do not know.

| Function | `value` of an output (`out`) | `value` of an input | `edge` |
|----------|------------------------------|---------------------|--------|
| `open()` | Always works | Only for reading. Otherwise, it fails with `EACCES` | The same |
| `read()` | Returns what was written last | Returns the level | Waits for the next change, and returns the level after it |
| `read()` again | The end of the file. Open it again, or use `pread()` with the offset 0 | The same | Waits for the next change |
| `write()` | `0`, `1` or `toggle`, which changes it to the opposite. An end of the line after it is allowed. Of several lines, only the first one is done, and the result is its size: the C library then writes the rest again | Fails with `EBADF` | The same |
| `poll()` | It can always be read and written | It can always be read | It can be read after a change |
| `lseek()`, `pread()` | As in any file | The same | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A regular file, with the size 2 | The same | A character device |

A read never returns less than the level and the end of the line, unless the buffer is smaller. For `edge`, it then fails with `EMSGSIZE`, and the change is not lost.

For `edge`:

- Only changes after `open()` count.
- Reading `value` does not take a change away.
- If the level changes more than once between two reads, the container only gets one of them, with the level of this moment. So with `edge=rising`, a read can return `0`: the button was pressed, and is not pressed anymore.
- With `O_NONBLOCK`, a read fails with `EAGAIN` if there was no change.
- Mechanical buttons bounce: one press gives several changes, and so does the release, also with `edge=rising`. The driver does not filter them. Wait some milliseconds after the first one, and then read `value`, as in the [example](#a-button).

If `value` of an output is open more than once in a container, all of them are the same pin, and `toggle` works as expected.

## Errors

| Function  | Error      | Reason |
|-----------|------------|--------|
| `open()`  | `EACCES`   | `value` of an input, or `edge`, was opened for writing |
| `open()`  | `EISDIR`   | The directory was opened for writing. Use `PATH/value` |
| `open()`  | `ENOENT`   | There is no such file, for example `edge` without this option |
| `write()` | `EINVAL`   | It is not `0`, `1` or `toggle` |
| `read()`  | `EMSGSIZE` | Only `edge`: the buffer has less than 2 bytes |
| `read()`  | `EAGAIN`   | Only `edge`, with `O_NONBLOCK`: there was no change |
| `read()`, `write()` | Others, such as `EIO` | The driver of the system failed. On Linux, `ENODEV` means that the chip was removed, such as a USB adapter |

The container is not created if there is no such name, port or pin, if the pin cannot be configured in this way, or if [a container already has it](#one-container-for-each-pin). For example, not every port has interrupts, which `edge` needs. [Mounting](../Mounting.md#errors) has the messages.

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| The driver | Yes | Yes | Yes |
| Option `name` | The [name of the line](#names-and-ports-on-linux), such as `GPIO17` | Every `/dev/NAME` that is a [pin](#names-and-ports-on-nuttx) | The [aliases](#names-and-ports-on-zephyr) `led0` to `led15` and `sw0` to `sw15` |
| Options `port` and `pin` | Yes. The port is [`gpiochip0`](#names-and-ports-on-linux), or the label of the chip | Yes. `port=gpio0,pin=N` is [`/dev/gpioN`](#names-and-ports-on-nuttx) | Yes |
| Options `low` and `pull` | Yes, also with `name` | Yes, but not with `name` | The same |
| `out` or `edge`, and the pin has another type | The kernel configures the pin, if the chip can do it | Not every pin can be [changed](#names-and-ports-on-nuttx). Then the container is not created | The driver configures the pin, if the port can do it |
| Two names for the [same pin](#one-container-for-each-pin) | Ocre refuses the second one | Ocre only sees it if it is the same device | Ocre refuses the second one, except for a [LED behind another driver](#names-and-ports-on-zephyr) |
| A pin of a container that is [stopped](#one-container-for-each-pin) | Only the containers of the same working directory cannot have it | No container can have it | The same |
| The level of an output when the container ends | The [chip decides](#when-the-pin-is-configured), and `0` when it starts again | It stays | It stays |
| `pull`, and the chip has no such resistor | The kernel ignores it | The driver of the pin decides | The driver of the port decides |
| How many files `edge` of a pin can be open | No limit | `CONFIG_DEV_GPIO_NPOLLWAITERS` less one. The firmware sample has 8, and the default of NuttX is 1 | No limit |
| In the simulator and in QEMU | The [module `gpio-sim`](../../../contributing/tests/EndToEndTests.md#pins-on-linux) of the kernel | `led0`, which is connected to `sw0`. In the simulator, also the pins 0 to 3 of the port `gpio0`, which are connected to nothing | `led0`, and in the simulator also the other pins of the port `gpio0`. |
| Option of the build | It is always there, except with `-DOCRE_VFS_GPIO=OFF` | `CONFIG_OCRE_VFS_GPIO`. Enabled by default with `CONFIG_DEV_GPIO`, if `CONFIG_DEV_GPIO_NPOLLWAITERS` is not 0 | `CONFIG_OCRE_VFS_GPIO`. Enabled by default with `CONFIG_GPIO` <!-- only: nuttx, zephyr --> |

<!-- only: nuttx, zephyr -->

So with a [`name`](#names) that the boards have, the same command works on all the systems. The [firmware](../../../building/samples/firmware.md) sample has the driver on all the real boards.

<!-- end -->

## Examples

### Blink

This program changes a LED each time that a [timer](timer.md) expires, and prints the level. Save it as `blink.c`:

<!-- file: blink.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int led = open("/dev/led/value", O_RDWR);
	int tick = open("/dev/tick", O_RDONLY);
	char text[32];

	if (led < 0 || tick < 0) {
		perror("open");
		return 1;
	}

	for (int i = 0; i < 4; i++) {
		if (read(tick, text, sizeof(text)) <= 0 || write(led, "toggle", 6) != 6) {
			perror("blink");
			return 1;
		}

		ssize_t size = pread(led, text, sizeof(text), 0);

		printf("The LED is %.*s", (int)size, text);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o blink.wasm blink.c
ocre-image build -t blink:1.0 -o blink.tar blink.wasm
```

Then load `blink.tar`, as in the [first example](../README.md#the-first-example).

On Linux, with a LED on the pin 17 of the first chip:

<!-- run: linux-gpio -->

```sh
ocre run --rm -D /dev/led=gpio,port=gpiochip0,pin=17,out -D /dev/tick=timer,every=500 blink:1.0
```

```
The LED is 1
The LED is 0
The LED is 1
The LED is 0
```

<!-- only: nuttx, zephyr -->

On NuttX and Zephyr, the [name](#names) of the LED is the same on all the boards. This also works in the [simulator of NuttX](../../../building/boards/nuttx/simulator.md):

<!-- run: nuttx -->

```sh
ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/tick=timer,every=500 blink:1.0
```

```
The LED is 1
The LED is 0
The LED is 1
The LED is 0
```

In the simulator of Zephyr, use the firmware of the [first example](../README.md#the-first-example). There, `led0` is the pin 0 of the port `gpio0`, so this is the same LED:

<!-- run: firmware -->

```sh
ocre run --rm -D /dev/led=gpio,port=gpio0,pin=0,out -D /dev/tick=timer,every=500 blink:1.0
```

```
The LED is 1
The LED is 0
The LED is 1
The LED is 0
```

<!-- end -->

### A button

This program counts how many times a button was pressed, and ends after 3 times. Save it as `button.c`:

<!-- file: button.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int button = open("/dev/button/edge", O_RDONLY);
	int value = open("/dev/button/value", O_RDONLY);
	int count = 0;
	char level[2];

	if (button < 0 || value < 0) {
		perror("/dev/button");
		return 1;
	}

	while (count < 3) {
		if (read(button, level, sizeof(level)) != sizeof(level)) {
			perror("/dev/button/edge");
			return 1;
		}

		/* The button bounces, so ignore the changes of the next 20 ms */

		usleep(20000);
		fcntl(button, F_SETFL, O_NONBLOCK);
		read(button, level, sizeof(level));
		fcntl(button, F_SETFL, 0);

		if (pread(value, level, sizeof(level), 0) != sizeof(level)) {
			perror("/dev/button/value");
			return 1;
		}

		/* It also bounces when it is released, but then it is not pressed after this time */

		if (level[0] == '1') {
			printf("pressed %d\n", ++count);
			fflush(stdout);
		}
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o button.wasm button.c
ocre-image build -t button:1.0 -o button.tar button.wasm
```

Then load `button.tar`, as in the [first example](../README.md#the-first-example).

On Linux, with a button that connects the pin 27 to the ground:

<!-- not run: it needs somebody who presses the button -->

```sh
ocre run --rm -D /dev/button=gpio,port=gpiochip0,pin=27,low,pull=up,edge=rising button:1.0
```

`low` makes `1` mean pressed. So `edge=rising` is when it is pressed, although the voltage falls.

<!-- only: nuttx, zephyr -->

On a [board](#names) with a button, this is the same on NuttX and Zephyr:

<!-- not run: it needs somebody who presses the button -->

```sh
ocre run --rm -D /dev/button=gpio,name=sw0,edge=rising button:1.0
```

On Zephyr, the button does not need a name. For a button on pin 0 of the port `gpio0`, which connects it to the ground, as on the ESP32-S3-DevKitC-1:

<!-- not run: it needs somebody who presses the button. The system test vfs does this with the same program. -->

```sh
ocre run --rm -D /dev/button=gpio,port=gpio0,pin=0,low,pull=up,edge=rising button:1.0
```

<!-- end -->
