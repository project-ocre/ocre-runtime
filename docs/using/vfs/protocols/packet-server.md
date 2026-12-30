<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# packet-server

A server that accepts connections with packets. This page is for anyone who writes a container that is such a server, or a driver that serves this protocol.

**Stable:** this does not change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.values="/dev/values=packet-server"
```

It has no words. The driver is [`stream`](../drivers/stream.md) with `server` and `packet`:

```
-D /dev/values=stream,name=values,packet,server
```

It works as a [`server`](server.md#what-the-program-can-rely-on), but the files that `accept()` returns are [`packets`](packets.md#what-the-program-can-rely-on). A client needs the option `packet` too. Otherwise, its `open()` fails with `EPROTOTYPE`.
