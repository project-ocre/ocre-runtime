<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# timerfd

A timer in the binary format of `timerfd` of Linux. This page is for anyone who builds a container from a program that uses `timerfd_create()`, or writes a driver that serves this protocol.

**Experimental:** the format can still change in a later version of Ocre. The functions of the library do not change.

```dockerfile
LABEL org.project-ocre.need.timerfd="/dev/timerfd=timerfd"
```

It has no words. The driver is [`timerfd`](../drivers/timerfd.md). It reaches nothing outside of the container, so Ocre [mounts it by itself](../../../containers/ImageFormat.md#automatic-mounts) if the user gives nothing for this path. So with this label, the user does not have to know about it.

The library of the Ocre SDK always opens `/dev/timerfd`. Do not use another path with it.

These sections of the page of the driver are the specification of this protocol: [Functions](../drivers/timerfd.md#functions), [Format](../drivers/timerfd.md#format) and the [errors](../drivers/timerfd.md#errors).

For a new program, [`timer`](timer.md) is simpler.
