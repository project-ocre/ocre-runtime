<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# From ocre:api to virtual files

Older versions of Ocre had the capability `ocre:api`. It was for timers, pins, messages and sensors, with functions such as `ocre_timer_create()`, from `ocre_api.h` of the Ocre SDK. It does not exist anymore. [Virtual files](../using/vfs/README.md) replace it: the container only needs its C library, the same image works on Linux, NuttX and Zephyr, and it can wait for several things at the same time with `poll()`.

**There is no replacement for the sensors.**

The drivers of this page, `timer`, `timerfd`, `gpio` and `messages`, are still [experimental](../using/vfs/README.md#stable-and-experimental): what the container reads and writes there can change in a later version of Ocre.

## What happens with an old image

The program has to be compiled again. There are two ways:

- **Without changing its source code:** the [Ocre SDK](https://github.com/project-ocre/ocre-sdk#ocre_api) has the library `ocre_api`, with the same functions as before, but on top of virtual files. It uses them at fixed paths, such as `/dev/timerfd`, and its page has the options `-D` for them.
- **With virtual files:** the rest of this page has what to use for each function. This is better for a program that you still develop.

Until then, its container is not created:

| The reason in the message | What it means |
|---------|--------|
| `The capability 'ocre:api' does not exist anymore. Use virtual files instead, with the option '-D'` | The command has `-k ocre:api`. Replace it with one `-D` for each thing that the container needs |
| `The image needs '...' of 'ocre:api', which does not exist anymore. Use virtual files instead` | The program calls this function |

## Example

This is the beginning of `blinky`, an old example of the Ocre SDK, without the checks for errors. It needed `-k ocre:api`:

<!-- not run: these functions do not exist anymore -->

```c
#include <stdbool.h>
#include <stdio.h>
#include <ocre_api.h>

static void blink(void)
{
	static int count = 0;

	printf("blink %d\n", ++count);
}

int main(void)
{
	ocre_register_timer_callback(1, blink);
	ocre_timer_create(1);
	ocre_timer_start(1, 1000, true);

	while (1) {
		ocre_process_events();
		ocre_sleep(10);
	}
}
```

This one does the same with a virtual file, and ends after three times. There are no callbacks: `read()` waits until the timer expires. Save it as `ticks.c`:

<!-- file: ticks.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int tick = open("/dev/tick", O_RDWR);
	char line[32];

	if (tick < 0 || write(tick, "every 1000", 10) < 0) {
		perror("/dev/tick");
		return 1;
	}

	for (int count = 1; count <= 3 && read(tick, line, sizeof(line)) > 0; count++) {
		printf("blink %d\n", count);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o ticks.wasm ticks.c
ocre-image build -t ticks:1.0 -o ticks.tar ticks.wasm
```

Then load `ticks.tar`, as in the [first example](../using/vfs/README.md#the-first-example).

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /dev/tick=timer ticks:1.0
```

```
blink 1
blink 2
blink 3
```

The page of the driver `gpio` has a [program that blinks a real LED](../using/vfs/drivers/gpio.md#blink).

## Events

| With `ocre:api` | With virtual files |
|-----------------|--------------------|
| `ocre_process_events()`, `ocre_get_event()`, `ocre_register_dispatcher()` | `read()` waits for one file. For several ones, use `poll()` first, as in [this example](../using/vfs/drivers/timer.md#example) |

## Timers

If the image [says that it needs](BuildingImages.md#say-what-the-program-needs) `/dev/tick=timer`, no option is necessary. The driver is [`timer`](../using/vfs/drivers/timer.md). For example, `/dev/tick` is a timer that the program starts:

```sh
ocre run -D /dev/tick=timer my-image
```

| With `ocre:api` | With virtual files |
|-----------------|--------------------|
| `ocre_timer_create(id)` | `open("/dev/tick", O_RDWR)`. Each `open()` gives another timer |
| `ocre_timer_start(id, 500, 1)` | Write `every 500`. Or choose it in the command, with `-D /dev/tick=timer,every=500` |
| `ocre_timer_start(id, 500, 0)` | Write `once 500`, or `-D /dev/tick=timer,once=500` |
| `ocre_register_timer_callback()` | `read()`, which waits until the timer expires |
| `ocre_unregister_timer_callback()` | Do not read it anymore |
| `ocre_timer_stop(id)` | Write `stop` |
| `ocre_timer_delete(id)` | `close()` |
| `ocre_timer_get_remaining(id)` | Not possible. Remember when it was started, with `clock_gettime()`, or use the driver [`timerfd`](../using/vfs/drivers/timerfd.md), which tells it |

## Pins

The driver is [`gpio`](../using/vfs/drivers/gpio.md). For example, a LED and a button that have a name in the board:

```sh
ocre run --rm -D /dev/led=gpio,name=led0,out -D /dev/button=gpio,name=sw0,edge=both my-image
```

Each pin is a directory. The program uses the files in it, such as `/dev/led/value`.

| With `ocre:api` | With virtual files |
|-----------------|--------------------|
| `ocre_gpio_init()` | Nothing |
| `ocre_gpio_configure_by_name("led0", OCRE_GPIO_DIR_OUTPUT)` | `-D /dev/led=gpio,name=led0,out` |
| `ocre_gpio_configure(port, 7, OCRE_GPIO_DIR_OUTPUT)` | `-D /dev/led=gpio,port=gpio0,pin=7,out`. On Zephyr, the port is its [label](../using/vfs/drivers/gpio.md#names-and-ports-on-zephyr), and not a number. On Linux, it is the [chip](../using/vfs/drivers/gpio.md#names-and-ports-on-linux), such as `gpiochip0`. On NuttX, it is always [`gpio0`](../using/vfs/drivers/gpio.md#names-and-ports-on-nuttx) |
| `ocre_gpio_configure(port, 13, OCRE_GPIO_DIR_INPUT)` | `-D /dev/button=gpio,port=gpio0,pin=13,pull=up`. Before, an input always had this resistor |
| `ocre_gpio_pin_set()`, `ocre_gpio_set_by_name()` | Write `1` or `0` to `/dev/led/value`. With `name`, `1` means on. Before, it always meant high |
| `ocre_gpio_pin_toggle()`, `ocre_gpio_toggle_by_name()` | Write `toggle` to the same file |
| `ocre_gpio_pin_get()`, `ocre_gpio_get_by_name()` | `pread()` of `/dev/button/value`, with the offset 0. It returns `0` or `1` as text. With `name`, `1` means on or pressed. Before, it always meant high |
| `ocre_register_gpio_callback()`, `ocre_gpio_register_callback()`, `ocre_gpio_register_callback_by_name()` | The option `edge=both`. Then `read()` of `/dev/button/edge` waits for a change, and returns the level after it |
| `ocre_unregister_gpio_callback()`, `ocre_gpio_unregister_callback()`, `ocre_gpio_unregister_callback_by_name()` | `close()` |

## Messages

The driver is [`messages`](../using/vfs/drivers/messages.md). For example, a container that can use all the topics:

```sh
ocre run -D /dev/bus=messages my-image
```

| With `ocre:api` | With virtual files |
|-----------------|--------------------|
| `ocre_publish_message("temperature", type, data, size)` | Open `/dev/bus/temperature` for writing, and `write()` the data. At most 1024 bytes |
| `ocre_subscribe_message("temperature")` | Open `/dev/bus/temperature` for reading |
| `ocre_register_message_callback()` | `read()`, which waits for the next message and returns exactly one |
| `ocre_unregister_message_callback()` | `close()` |
| `ocre_messaging_free_module_event_data()` | Nothing. The message is in the buffer of the program |
| `ocre_msg_system_init()` | Nothing |
| A subscription to the beginning of a topic | Open each topic. Or open [`/dev/bus/.all`](../using/vfs/drivers/messages.md#all-the-topics), which gets all of them, with their names |
| The content type | There is none. Put it in the message, or in the name of the topic |
| A topic such as `Home/Room 1` | The names have [rules](../using/vfs/drivers/messages.md#options). For example, use `home.room-1` |
| Publishing without a subscriber is an error | It is not an error, and the message is lost |

## The rest

| With `ocre:api` | With virtual files |
|-----------------|--------------------|
| `ocre_sleep(500)` | `usleep(500000)` |
| `ocre_pause()` | Usually not needed, because `read()` and `poll()` wait. Otherwise, `sleep()` in a loop |
| `uname()` with `struct _ocre_posix_utsname` | `uname()` of the C library, with `sys/utsname.h`. It only knows about WASI, and not about the board |
| `ocre_sensors_...()` | There is no driver for sensors. An application that uses the Ocre Library can [add its own one](../building/application/WritingDrivers.md) |
