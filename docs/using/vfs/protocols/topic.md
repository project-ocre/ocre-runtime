<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# topic

Messages from one container to all the others that are interested. This page is for anyone who writes a container that sends or gets messages, or a driver that serves this protocol.

**Experimental:** the format can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.temperature="/dev/temperature=topic,ro,about=The temperature in degrees Celsius"
```

## Words

| Word | The program |
|---|---|
| None | Sends and gets messages |
| `ro` | Only gets messages |
| `wo` | Only sends messages |
| `lost` | Expects one more line before each message, with the number of messages that were [lost](../drivers/messages.md#lost-messages) |

`lost` changes what a read returns. So the user must also give the option `lost`, or not give it if the need does not have the word. With `wo` it has no meaning, and no driver has both.

## Which driver fits

The driver is [`messages`](../drivers/messages.md) with the option `topic`. The user chooses the name of the topic. The image can say in `about` what the messages are.

| Option `-D` | Serves |
|---|---|
| `/dev/temperature=messages,topic=temperature` | `topic`, `topic,ro` and `topic,wo` |
| `/dev/temperature=messages,topic=temperature,ro` | `topic,ro` |
| `/dev/temperature=messages,topic=temperature,wo` | `topic,wo` |
| `/dev/temperature=messages,topic=temperature,ro,lost` | `topic,ro,lost` |

## What the program can rely on

These sections of the page of the driver are the specification of this protocol: [Functions](../drivers/messages.md#functions), with its rules, [Lost messages](../drivers/messages.md#lost-messages), and the [errors](../drivers/messages.md#errors). In short:

- One `write()` is one message, of 1 to 1024 bytes. It never waits.
- One `read()` returns one message. It waits for the next one, and never returns the end of the file.
- A reader that is too slow loses the oldest messages. If a message must never be lost, use a [`connection`](connection.md).
