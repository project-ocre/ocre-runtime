<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# mmio

A file that is the registers of a device. The offset in the file is the offset of the register. Use it for a device that neither the system nor Ocre has a driver for. If there is one, such as [`gpio`](gpio.md), use that one.

It works on NuttX and Zephyr, where programs can use the registers directly, and not on Linux. It is not [enabled](#differences-between-the-systems) by default. Read about its [security](#security) before.

**Experimental:** this driver can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

## Options

```
-D PATH=mmio,addr=ADDRESS,size=BYTES[,width=1|,width=2|,width=4][,ro]
```

| Option         | What it does |
|----------------|--------------|
| `addr=ADDRESS` | Address of the first register, such as `0x40000000`. Needed |
| `size=BYTES`   | How many bytes there are from the first register to the end of the last one. Needed |
| `width=N`      | The size of each register, in bytes: 1, 2 or 4, which is the default |
| `ro`           | The container can only read |

`addr` and `size` must be multiples of `width`.

### One container for each register

Each register belongs to one container, from when it is created until it is removed, also while it is stopped, and also with `ro`. If one of the registers already belongs to a container, another container with it is not created. This is the same for two `-D` of one container. It is fine if one range begins where the other one ends.

The reason is `A container already has ...`, with the addresses. To give the registers to another container, remove the first one. With `ocre run --rm`, a container is removed when it ends.

Ocre does not know what else uses a device: the system, its drivers, or another driver of Ocre. For example, a container can have a pin with [`gpio`](gpio.md), and another one the registers of its port.

## Functions

| Function | What it does |
|----------|--------------|
| `open()` | Always works for reading, and for writing without `ro` |
| `pread()` | Reads one or more registers, from an offset |
| `pwrite()` | Writes one or more registers |
| `read()`, `write()`, `lseek()` | The same, with a position. It moves by the size of what was read or written |
| `poll()` | It can always be read and written. It does not wait for the device |
| `stat()`, `fstat()` | A regular file, with the size of the option |
| `ftruncate()` | Fails with `EINVAL` |

- Each register is read or written exactly once, in order, with one access of its size.
- After the last register, a read returns 0, and a write fails with `ENOSPC`. If only a part is after it, the rest is done.
- The values have the byte order of the processor. A container always uses little endian, as Cortex-M does.

**Do not use the functions of `stdio.h`.** They read more than what was asked for. This can change the device, because reading some registers has an effect.

There are no interrupts. To wait for a device, read its registers again and again, for example with a [timer](timer.md).

## Errors

| Function | Error | Reason |
|----------|-------|--------|
| `open()` for writing | `EROFS` | The option `ro` |
| `pread()`, `pwrite()`, `read()`, `write()` | `EINVAL` | The offset or the size is not a multiple of `width` |
| `pwrite()`, `write()` | `ENOSPC` | It starts after the last register |

The container is not created if the options are wrong, if the addresses are not [allowed](#security), or if [a container already has](#one-container-for-each-register) one of the registers. [Mounting](../Mounting.md#errors) has the messages.

**If there is nothing at an address, the processor stops with a fault, and with it the whole device.** This also happens if the clock of the device is not enabled, on many microcontrollers. The driver cannot know this. So only choose addresses from the manual of the microcontroller.

## Security

Who can use this driver can control the whole system. For example, a DMA controller can copy all the memory. So:

- It has to be enabled in the build, with `CONFIG_OCRE_VFS_MMIO=y`.
- It only accepts addresses from `CONFIG_OCRE_VFS_MMIO_START` to `CONFIG_OCRE_VFS_MMIO_END`. For a Cortex-M, these are all the devices by default, from `0x40000000` to `0x5fffffff`. For other processors, set both. Make this range as small as possible.

This is about who creates the containers. The container itself can only access the registers from its options.

## Differences between the systems

| | Linux | NuttX | Zephyr |
|---|---|---|---|
| The driver | No, a program of Linux cannot use the registers directly | Yes, in a flat build (`CONFIG_BUILD_FLAT`) | Yes, on a processor without an MMU, such as an Arm Cortex-M |
| Option of the build | - | `CONFIG_OCRE_VFS_MMIO`. Not enabled by default | The same |
| Addresses that can be used | - | `CONFIG_OCRE_VFS_MMIO_START` to `CONFIG_OCRE_VFS_MMIO_END`. For a Cortex-M, all the devices by default. For the others, none | The same |

The container and the option `-D` are the same on NuttX and Zephyr. But the addresses and the registers are the ones of the microcontroller, so both only fit to this one.

## Example

This program reads a counter that a device increments 100 times each second. Save it as `counter.c`:

<!-- file: counter.c -->

```c
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

/* From the manual of the device */

#define COUNTER_100HZ 0x14

int main(void)
{
	int device = open("/dev/fpgaio", O_RDONLY);
	uint32_t before, after;

	if (device < 0 || pread(device, &before, sizeof(before), COUNTER_100HZ) != sizeof(before)) {
		perror("/dev/fpgaio");
		return 1;
	}

	sleep(1);

	if (pread(device, &after, sizeof(after), COUNTER_100HZ) != sizeof(after)) {
		perror("/dev/fpgaio");
		return 1;
	}

	printf("The counter %s\n", after != before ? "is running" : "does not change");

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o counter.wasm counter.c
```

The device is in the board MPS2 AN521, which QEMU simulates. There is no such device on Linux.

With NuttX, add `CONFIG_OCRE_VFS_MMIO=y` to the file `my-board.conf` of [this example](../../../building/boards/AddNuttxBoard.md#board-specific-configuration). From the root of the repository, build the firmware with the image, because this board has no network, and start it:

```sh
src/samples/firmware/nuttx/build.sh -c my-board.conf -i "$PWD/counter.wasm" mps2-an521
qemu-system-arm -M mps2-an521 -nographic -kernel build/firmware/nuttx
```

With Zephyr, build the firmware with the driver from the directory of the west workspace, and start it:

```sh
ocre-runtime/tests/system/cli/build.sh mps2/an521/cpu0 -DCONFIG_OCRE_VFS_MMIO=y
west build -t run
```

This firmware does not have the image, so download it. Inside of QEMU, the address of your computer is `10.0.2.2`: `ocre pull http://10.0.2.2:8000/counter.wasm`.

Then run the image. This is the same with NuttX and Zephyr:

<!-- run: qemu -->

```sh
ocre run --rm -D /dev/fpgaio=mmio,addr=0x50302000,size=0x20,ro counter.wasm
```

```
The counter is running
```

To change some bits of a register, read it, change them, and write it. For this, the mount has no `ro`, the file is open with `O_RDWR`, and the register is inside of `size`:

```c
uint32_t value;

pread(device, &value, sizeof(value), 0x1c);
value |= 1;
pwrite(device, &value, sizeof(value), 0x1c);
```

This is not atomic. If the system changes the same register in between, its change is lost.

If the processor is not a Cortex-M, also set the [range](#security) of the addresses that can be used.
