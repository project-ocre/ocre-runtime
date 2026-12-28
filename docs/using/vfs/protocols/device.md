<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# device

A character device of the host, such as a serial port. This page is for anyone who writes a container that needs one.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.modem="/dev/modem=device,about=A serial port with 115200 baud"
```

| Word | The program |
|---|---|
| None | Reads and writes |
| `ro` | Only reads |

The user gives it with the driver [`bind`](../drivers/bind.md#devices), or with `-v`:

<!-- not run: it only shows the options -->

```sh
ocre run -D /dev/modem=bind,src=/dev/ttyUSB0 my-image
```

- If the source is a file or a directory, the need does not fit.
- Zephyr has no such devices, so there the need can only be switched off.
- Ocre does not know which device it is. The program cannot configure it, for example its speed. So say in `about` what it has to be.

What the program can do with it is in the section [Devices](../drivers/bind.md#devices) of the driver.
