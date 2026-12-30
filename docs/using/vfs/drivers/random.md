<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# random

A file with random numbers, like `/dev/random` or `/dev/urandom` on Linux. Use it for keys, and for programs that open one of these files.

The container cannot notice on which system it runs: the functions, the results and the errors are the same. But not every system [has good random numbers](#differences-between-the-systems). <!-- only: nuttx, zephyr -->

**Experimental:** its options and its limits can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`random`](../protocols/random.md). If an image needs it, Ocre mounts this driver by itself, without the option `nowait`.

## Options

```
-D PATH=random[,nowait]
```

| Option   | What it does |
|----------|--------------|
| None     | Like `/dev/random`: nobody can predict the numbers, so they are good enough for keys. If the system is not ready yet, a read waits. This is only possible in the first moments after the system starts, and never again after that |
| `nowait` | Like `/dev/urandom`: a read never waits. The numbers are the same good ones if the system has them. **Otherwise, others can predict them,** so do not use them for keys |

Without `nowait`, a container never gets bad numbers. If the system can never have good ones, the container is not created.

## Functions

| Function | What it does |
|----------|--------------|
| `open()` | Always works, for reading, for writing or both. `O_APPEND` and `O_TRUNC` have no effect |
| `read()` | Returns random bytes: as many as the program asks for, but at most 256. Ask again for more |
| `read()` with `O_NONBLOCK` | If the system is not ready yet, fails with `EAGAIN` |
| `write()` | Returns the size, and discards the data |
| `poll()` | It can be read if the system is ready. It can always be written |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device, with the size 0 |
| `ftruncate()` | Fails with `EINVAL` |

`fread()`, and the functions of most languages that read an exact size, ask again until they have everything.

Several containers can have this file at the same time, and one container can have it in several paths. It gives a container nothing outside of itself: a container can only read random numbers, and what it writes goes nowhere.

## Errors

| Function | Error    | Reason |
|----------|----------|--------|
| `read()` | `EAGAIN` | Only with `O_NONBLOCK`, and never with the option `nowait` |
| `read()` | `EIO`    | The generator of the system does not work. The next read tries again |

The container is not created if:

| Reason | What to do |
|--------|------------|
| `This system has no random numbers that are good enough for keys. ...` | Use `nowait`, if it does not matter that others can predict the numbers |
| `The system cannot give random numbers: ...` | The generator of the system does not work |
| `The only option is nowait, which has no value` | Write only `nowait` |

## For anyone who knows /dev/random

- Linux accepts what is written, and mixes it into its numbers. Here it is discarded, because a container must not influence the numbers of the others. A program that saves a seed and writes it back still works.
- Linux returns more than 256 bytes for one read, and it accepts `lseek()` and `pread()`, which have no use for random numbers.

## This file or getentropy()

A container can always call `getentropy()` and `arc4random()`, or what its language has for random numbers, without any option. They use the function `random_get` of WASI, and not this file.

- For a program that opens `/dev/random` or `/dev/urandom`, use this file.
- On Linux, both have the same quality.
- **On NuttX and Zephyr, use this file for keys.** The numbers of `getentropy()` can be predictable there, and nothing tells the program. <!-- only: nuttx, zephyr -->

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| Where good numbers come from | The kernel | A generator in the hardware, or the [entropy pool](../../../building/application/NuttxConfiguration.md#random-numbers) if the board fills it when it starts | A generator [in the hardware](../../../building/application/ZephyrConfiguration.md#random-numbers) |
| Systems without them | None | The simulator, and microcontrollers without a generator. QEMU has them, with a [device](../../../building/boards/nuttx/qemu.md#start) | The simulator, QEMU, and microcontrollers without a generator <!-- only: nuttx, zephyr --> |
| Can a read wait | Only just after the computer starts | No | No <!-- only: nuttx, zephyr --> |
| Numbers with `nowait`, if there are no good ones | From the kernel, which is not ready yet | Calculated. They can be the same after each start | From the timer, or always the same in the simulator <!-- only: nuttx, zephyr --> |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_RANDOM`. Enabled by default | The same <!-- only: nuttx, zephyr --> |

**On the ESP32-S3, the numbers are only good while Wi-Fi or Bluetooth is running,** also without `nowait`. The chip does not tell this, so Ocre cannot check it. Connect the board before you create a container that makes keys. Its page has the details, for [NuttX](../../../building/boards/nuttx/esp32s3_devkitc.md#random-numbers) and for [Zephyr](../../../building/boards/zephyr/esp32s3_devkitc.md#random-numbers). <!-- only: nuttx, zephyr -->

While a generator in the hardware works, nothing can interrupt it. So one read returns at most 256 bytes, and the other containers can run in between. <!-- only: nuttx, zephyr -->

## Example

This program makes a key of 32 bytes. Save it as `key.c`:

<!-- file: key.c -->

```c
#include <stdio.h>

int main(void)
{
	FILE *random = fopen("/dev/random", "r");
	unsigned char key[32];

	if (!random) {
		perror("/dev/random");
		return 1;
	}

	/* Without this, the C library would read more than the key, and keep it in its memory */

	setvbuf(random, NULL, _IONBF, 0);

	/* Always check this. If it failed, the key would not be random. */

	if (fread(key, 1, sizeof(key), random) != sizeof(key)) {
		perror("/dev/random");
		return 1;
	}

	fclose(random);

	/* Use the key here */

	printf("The key has %zu bytes\n", sizeof(key));

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o key.wasm key.c
ocre-image build -t key:1.0 -o key.tar key.wasm
```

Then load `key.tar`, as in the [first example](../README.md#the-first-example).

<!-- run: linux -->

```sh
ocre run --rm -D /dev/random=random key:1.0
```

```
The key has 32 bytes
```

<!-- only: nuttx, zephyr -->

It is the same on a board with a generator, and in QEMU with NuttX. The simulators, and QEMU with Zephyr, have none, so there it only works with `nowait`. Others can predict this key, so only use it for tests:

<!-- run: firmware, nuttx -->

```sh
ocre run --rm -D /dev/random=random,nowait key:1.0
```

```
The key has 32 bytes
```

<!-- end -->
