<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# registers

A file that is the registers of a device. The offset in the file is the offset of the register. This page is for anyone who writes a container that controls such a device, or a driver that serves this protocol.

**Experimental:** it can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.adc="/dev/adc=registers,width=4,about=The ADC of the RP2350. Its address is 0x400a0000"
```

**Another device cannot replace it:** the program knows the registers. So say in `about` which device it is.

## Words

| Word | The program |
|---|---|
| `width=N` | Reads and writes registers of `N` bytes: 1, 2 or 4. Without it, 4 |
| `ro` | Only reads |

The width of the need and of the driver must be the same, because each access has exactly this size.

## Which driver fits

The driver is [`mmio`](../drivers/mmio.md), with the same `width`. Ocre does not check if the address and the size are the right ones.

Whoever gives registers to a container must trust it. Check the [security](../drivers/mmio.md#security) of the driver.

## What the program can rely on

[Functions](../drivers/mmio.md#functions) and [Errors](../drivers/mmio.md#errors) in the page of the driver are the specification of this protocol. In short: `pread()` and `pwrite()` access each register exactly once, in order. There are no interrupts.
