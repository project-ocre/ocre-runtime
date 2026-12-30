<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# topics

A directory with all the topics of a bus. The program chooses which ones it uses. This page is for anyone who writes a container that needs this, or a driver that serves it.

**Experimental:** the names and the format can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.bus="/dev/bus=topics,ro,about=All the messages, for the log"
```

If the program knows its topics, use one [`topic`](topic.md) for each of them. Then the user can choose their names, and allow only them.

## Words

They are the ones of [`topic`](topic.md#words), and are for all the files of the directory.

## Which driver fits

The driver is [`messages`](../drivers/messages.md) without the option `topic`, such as `-D /dev/bus=messages,ro`.

## What the program can rely on

| Path | What it is |
|---|---|
| `NAME` | The [topic](topic.md#what-the-program-can-rely-on) with this name. Every valid name can be opened |
| `.all` | All the messages of all the topics. The first line of each one is the name of its topic. Not with `wo` |

[All the topics](../drivers/messages.md#all-the-topics) in the page of the driver is the specification of this directory: the names, what a list of the directory has, and the format of `.all`.
