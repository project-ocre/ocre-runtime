<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# mmio

A file that is the registers of a device. The offset in the file is the offset of the register. Use it for a device that neither the system nor Ocre has a driver for. If there is one, such as [`gpio`](gpio.md), use that one.

It works on Linux, NuttX and Zephyr. In your own firmware, it is not [enabled](#differences-between-the-systems) by default. <!-- only: nuttx, zephyr -->

Read about its [security](#security) before you use it.

**Experimental:** this driver can still change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`registers`](../protocols/registers.md).

## Options

```
-D PATH=mmio,addr=ADDRESS,size=BYTES[,width=1|,width=2|,width=4][,ro]
```

| Option         | What it does |
|----------------|--------------|
| `addr=ADDRESS` | Address of the first register, such as `0x40000000`. On Linux, this is the [physical address](#where-the-registers-come-from-on-linux). Needed |
| `size=BYTES`   | How many bytes there are from the first register to the end of the last one. Needed |
| `width=N`      | The size of each register, in bytes: 1, 2 or 4, which is the default |
| `ro`           | The container can only read |

`addr` and `size` must be multiples of `width`.

### Where the registers come from on Linux

A program of Linux cannot use an address of the hardware directly. So Ocre asks the kernel for the registers, from the first of these that has them:

1. **A UIO device,** such as `/dev/uio0`. The administrator chooses which registers it has, and who can use it. This is the safe way. The directory `/sys/class/uio/uio0/maps/map0` has the numbers for the options. The address of the first register is the sum of `addr` and `offset`: if the registers do not start at the beginning of a page of memory, `addr` can be the address of this page. `size` is how many bytes there are from `addr`, and can be rounded up to complete pages. So if `offset` is not 0, there are fewer from the first register: use only the size that the registers of your device need. The kernel module `uio_pdrv_genirq` creates such a device for a node of the devicetree.
2. **`/dev/mem`,** which has all the addresses. Usually only root can use it. Many kernels refuse the memory of the system there, and some also the registers of a device that already has a driver.

All the registers have to be in the same UIO device, or none of them in any. If the user of Ocre cannot open the file, the container is not created. Ocre does not look for another way, and has no check of its own. For the [daemon](../../modes/daemon.md), this is the user of the daemon.

### One container for each register

Each register belongs to one container, from when it is created until it is removed, also while it is stopped, and also with `ro`. If one of the registers already belongs to a container, another container with it is not created. This is the same for two `-D` of one container. It is fine if one range begins where the other one ends.

The reason is `A container already has ...`, with the addresses. To give the registers to another container, remove the first one. With `ocre run --rm`, a container is removed when it ends.

**On Linux, a container that is stopped only has its registers for the containers of the same [working directory](../../../how-it-works/StateInformation.md),** as with a [pin](gpio.md#one-container-for-each-pin). While it runs, no other container can have them, also not one of another user. But Ocre only sees this for the same file in `/dev`. An [OCI container](../../OciImage.md) has its own files there. So an Ocre inside of it and one outside do not know from each other, and you have to take care that they do not have the same registers.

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
- The values have the byte order of the processor. A container always uses little endian, as Arm and x86 do.

**Do not use the functions of `stdio.h`.** They read more than what was asked for. This can change the device, because reading some registers has an effect.

There are no interrupts. To wait for a device, read its registers again and again, for example with a [timer](timer.md).

## Errors

| Function | Error | Reason |
|----------|-------|--------|
| `open()` for writing | `EROFS` | The option `ro` |
| `pread()`, `pwrite()`, `read()`, `write()` | `EINVAL` | The offset or the size is not a multiple of `width` |
| `pwrite()`, `write()` | `ENOSPC` | It starts after the last register |

The container is not created if the options are wrong, if the addresses are not [allowed](#security), or if [a container already has](#one-container-for-each-register) one of the registers. [Mounting](../Mounting.md#errors) has the messages.

**Only choose addresses from the manual of the processor.** The driver cannot know if there is something at an address. If there is nothing, or if the clock of the device is not enabled:

- On Linux, this depends on the processor. On Arm, the process of the container ends with the [exit code](../../cli/ocre.md#exit-status) 134. The other containers continue. If your own program uses the [Ocre Library](../../modes/library.md), all the containers are in its process, and the whole program ends.
- On NuttX and Zephyr, the processor stops with a fault, and with it the whole device. <!-- only: nuttx, zephyr -->

## Security

Whoever can use this driver can control the whole system. For example, a DMA controller can copy all the memory. So on Linux, use a UIO device, and give it to the user of Ocre. Do not run Ocre as root only for this. The permission of `/dev/mem` alone is not enough for another user: the kernel also wants the capability `CAP_SYS_RAWIO`, and who has it can change the whole system.

<!-- only: nuttx, zephyr -->

On NuttX and Zephyr:

- It has to be enabled in the build, with `CONFIG_OCRE_VFS_MMIO=y`. Our [firmware](../../../building/samples/firmware.md) has it. You can [leave it out](../../../building/samples/firmware.md#leave-out-a-feature).
- **All addresses of a processor with 32 bits are allowed by default,** as with `/dev/mem` on Linux: the registers of all the devices, and the RAM. So whoever can create containers can control the whole chip. This is everybody with a shell on the device, or with a key for the [remote control](../../RemoteControl.md#nuttx-and-zephyr).
- To allow only some addresses, set the first and the last one in the build. For example, for the devices of an Arm Cortex-M:

  ```text
  CONFIG_OCRE_VFS_MMIO_START=0x40000000
  CONFIG_OCRE_VFS_MMIO_END=0x5fffffff
  ```

- Our firmware for the simulators does not allow any address, because there are no registers: the addresses are the ones of the process of the simulator. Its configuration has `CONFIG_OCRE_VFS_MMIO_END=0x0` for this. Do the same if you build your own application for a simulator.

**On the ESP32-S3, never write to the registers of the eFuses, from `0x60007000`. This cannot be undone, and can break the board for good.** Other chips have such registers too, for example the ones of the OTP memory of the RP2350. Check the manual before you write to an address.

<!-- end -->

This is about who creates the containers. The container itself can only access the registers from its option `-D`.

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| The driver | Yes | Yes, in a flat build (`CONFIG_BUILD_FLAT`) | Yes, on a processor without an MMU, such as an Arm Cortex-M |
| Option of the build | It is always there, except with `-DOCRE_VFS_MMIO=OFF` | `CONFIG_OCRE_VFS_MMIO`. Not enabled by default | The same <!-- only: nuttx, zephyr --> |
| Registers of a container that is [stopped](#one-container-for-each-register) | Only the containers of the same working directory cannot have them | No container can have them | The same |
| Addresses that can be used | The ones of a [UIO device](#where-the-registers-come-from-on-linux), or of `/dev/mem` | `CONFIG_OCRE_VFS_MMIO_START` to `CONFIG_OCRE_VFS_MMIO_END`. By default, [all of them](#security) | The same |

The container and the option `-D` are the same on all the systems. But the addresses and the registers are the ones of the processor, so both only fit to this one. <!-- only: nuttx, zephyr -->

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
ocre-image build -t counter:1.0 -o counter.tar counter.wasm
```

Then load `counter.tar`, as in the [first example](../README.md#the-first-example).

On Linux, this would be a device whose UIO device has the address `0x50302000`:

<!-- not run: it needs this device -->

```sh
ocre run --rm -D /dev/fpgaio=mmio,addr=0x50302000,size=0x20,ro counter:1.0
```

<!-- only: nuttx, zephyr -->

The device is in the board MPS2 AN521, which QEMU simulates.

With NuttX, use the file `my-board.conf` of [this example](../../../building/boards/AddNuttxBoard.md#board-specific-configuration). From the root of the repository, build the firmware with the image, because this board has no network, and start it:

```sh
src/samples/firmware/nuttx/build.sh -c my-board.conf -i "$PWD/counter.tar" mps2-an521
qemu-system-arm -M mps2-an521 -nographic -kernel build/firmware/nuttx
```

With Zephyr, build the firmware from the directory of the west workspace, and start it:

```sh
west build -p always -b mps2/an521/cpu0 ocre-runtime/src/samples/firmware/zephyr
west build -t run
```

This firmware does not have the image, so load it from a [web server](../../Images.md#to-a-device). Inside of QEMU, the address of your computer is `10.0.2.2`: `ocre load http://10.0.2.2:8000/counter.tar`.

Then run the image. This is the same with NuttX and Zephyr:

<!-- run: qemu -->

```sh
ocre run --rm -D /dev/fpgaio=mmio,addr=0x50302000,size=0x20,ro counter:1.0
```

```
The counter is running
```

<!-- end -->

To change some bits of a register, read it, change them, and write it. For this, the mount has no `ro`, the file is open with `O_RDWR`, and the register is inside of `size`:

```c
uint32_t value;

pread(device, &value, sizeof(value), 0x1c);
value |= 1;
pwrite(device, &value, sizeof(value), 0x1c);
```

This is not atomic. If the system changes the same register in between, its change is lost.
