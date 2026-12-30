<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# null

A file that is always empty, and discards what is written, like `/dev/null` of Linux. This page is for anyone who writes a container that uses `/dev/null`, or a driver that serves this protocol.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.null="/dev/null=null"
```

It has no words. The driver is [`null`](../drivers/null.md). It reaches nothing outside of the container, so Ocre [mounts it by itself](../../../containers/ImageFormat.md#automatic-mounts) if the user gives nothing for this path. So with this label, a program that opens `/dev/null` always works.

[Functions](../drivers/null.md#functions) in the page of the driver is the specification of this protocol.

The driver `null` can also take the place of another protocol, with a warning: check [when a protocol fits](../../../containers/ImageFormat.md#when-a-protocol-fits).
