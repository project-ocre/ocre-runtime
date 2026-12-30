<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# random

A file with random bytes that nobody can predict, like `/dev/random` of Linux. This page is for anyone who writes a container that makes keys, or a driver that serves this protocol.

**Experimental:** its limits can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.random="/dev/random=random"
```

It has no words. The driver is [`random`](../drivers/random.md). It gives the container nothing from outside, so Ocre [mounts it by itself](../../../containers/ImageFormat.md#automatic-mounts) if the user gives nothing for this path.

- The automatic mount never has the option `nowait`. So on a system without good random numbers, such as a simulator, the container is not created, and the message says why.
- On the ESP32-S3, the numbers are only good while Wi-Fi or Bluetooth is running. Ocre cannot check this, so the container is created without a message. Check [what to do](../drivers/random.md#differences-between-the-systems).
- The user can still give `-D /dev/random=random,nowait`, which fits too. Then others can possibly predict the numbers. The program cannot notice this.

[Functions](../drivers/random.md#functions) and [Errors](../drivers/random.md#errors) in the page of the driver are the specification of this protocol. In short: a `read()` returns at most 256 bytes, so read in a loop. Always check that the read did not fail.
