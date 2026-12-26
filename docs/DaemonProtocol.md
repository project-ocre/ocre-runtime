<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Daemon protocol

This is how a client talks to the [daemon](programs/daemon.md) on Linux. You only need it to change the daemon, or to write a client in another language. A client in C can use the [client library](programs/daemon.md#client-library) instead.

The same messages are used to talk to the supervisor of a container, by the daemon and by the [daemonless](programs/daemonless.md) program. A supervisor only knows about its own container.

`ocred` on NuttX does not use this protocol. It has [its own messages](programs/nuttx.md#how-it-works).

The code is in `src/ipc`: `protocol.h` has the messages and `transport.h` has the socket.

## Connection

The daemon listens on a UNIX domain socket of type `SOCK_STREAM`. The default path is `/tmp/ocre.sock`, or `/run/ocre/ocre.sock` in the [package](Packages.md).

There is one connection for each request:

1. The client connects and sends one request.
2. The daemon sends one response and closes the connection.

The client must not send anything after the request, but it can shut down its side of the connection.

The client has 10 seconds to send the whole request, and then 10 seconds to receive the response once it is ready. After this the daemon closes the connection. There is no limit for how long the daemon takes to respond, because some requests wait for a container.

There is no authentication. The permissions of the socket decide who can connect: the user that runs the daemon and, with the option `-G`, a group.

## Frames

Each message is a list encoded in [CBOR](https://www.rfc-editor.org/rfc/rfc8949). To know where it ends without decoding it, the list is wrapped in a CBOR byte string:

| First byte     | Length of the message             |
| -------------- | --------------------------------- |
| `0x40`-`0x57`  | First byte minus `0x40`           |
| `0x58`         | In the next byte                  |
| `0x59`         | In the next 2 bytes, big endian   |

Anything else is refused. So the maximum length of a message is 65535 bytes.

The lists can have a definite or an indefinite length. Strings are CBOR text strings of definite length and cannot contain a zero byte.

## Requests

A request is this list:

| Element    | Type          | Description                                    |
| ---------- | ------------- | ---------------------------------------------- |
| version    | uint          | Version of the protocol. Currently 1           |
| command    | uint          | One of the commands below                      |
| id         | string or nil | ID of the container, or name of the volume or image |
| parameters |               | Zero or more elements, depending on the command |

All the parameters of the command are mandatory, and there cannot be any other.

| Command | Name                  | id       | Parameters  | Response                                       |
| ------- | --------------------- | -------- | ----------- | ---------------------------------------------- |
| 1       | Create container      | optional | see below   | `string` is the ID of the new container        |
| 2       | Get container         | required |             | No error if the container exists               |
| 3       | Remove container      | required |             | `result` is 0 on success                       |
| 4       | Get container count   | ignored  |             | `result` is the number of containers           |
| 5       | Get containers        | ignored  | max: int    | `strings` are the IDs, at most `max`, and `result` is how many |
| 6       | Get working directory | ignored  |             | `string` is the absolute path                  |
| 7       | Start container       | required | see below   | `result` is negative on failure. Otherwise see below |
| 8       | Get status            | required |             | `result` is a value of `ocre_container_status_t` |
| 9       | Get image             | required |             | `string` is the name of the image              |
| 10      | Is detached           | required |             | `result` is 1 if detached, or 0                |
| 11      | Pause container       | required |             | `result` is 0 on success                       |
| 12      | Unpause container     | required |             | `result` is 0 on success                       |
| 13      | Stop container        | required |             | `result` is 0 on success                       |
| 14      | Kill container        | required |             | `result` is 0 on success                       |
| 15      | Wait for container    | required |             | `result` is the exit status                    |
| 16      | Attach to container   | required |             | `result` is 1 if it gets the input, 0 if not, and negative on failure |
| 17      | Remove volume         | required |             | `result` is 0 on success, 1 if a container uses it, and negative on failure |
| 18      | Remove image          | required |             | `result` is 0 on success, 1 if a container uses it, and negative on failure |
| 19      | Get images            | optional |             | `result` is how many, or negative on failure. `strings` has 3 strings for each image: name, size in bytes, and SHA-256 |
| 20      | Get volumes           | ignored  |             | `result` is how many, or negative on failure. `strings` are the names |
| 21      | Pull image            | required | url: string | `result` is 0 on success, 1 if there is already an image with this name, and negative on failure |
| 22      | Container logs        | required | follow: bool | `result` is 0 on success, and negative on failure |

Get images only returns the one with this name if there is an ID, and fails if it does not exist. The SHA-256 is 64 hexadecimal digits, or empty if the image is empty.

The commands do the same as the functions with similar names in `ocre/context.h` and `ocre/container.h`. The exit status must be read with the `OCRE_WIFEXITED()` family of macros from `ocre/container.h`.

### Create container

| Parameter    | Type                   | Description                                        |
| ------------ | ---------------------- | -------------------------------------------------- |
| image        | string or nil          | Name of the image. It fails if it is nil           |
| runtime      | string or nil          | Name of the runtime engine, or nil for the default |
| detached     | bool                   | The start command does not wait for the exit       |
| auto_remove  | bool                   | Remove the container when it exits, or if it fails to start |
| interactive  | bool                   | Keep the input of a detached container open, to attach to it |
| restart      | string or nil          | Restart policy, as in the `--restart` option. Nil is the same as `no` |
| argv         | list of strings or nil | Arguments, without the name of the program         |
| envp         | list of strings or nil | Environment variables, as `NAME=value`             |
| capabilities | list of strings or nil | Capabilities                                       |
| mounts       | list of strings or nil | Mounts, as `source:destination[:ro]`               |
| devices      | list of strings or nil | [Virtual files](vfs/Mounting.md), as `path=driver[,option[=value]]...` |

If the ID is nil, the daemon chooses a random one.

### Start container

The parameters are 3 booleans, for the standard input, output and error. Each is true if the user has chosen a specific file for it, and false if it is just the one of the client process.

The client must also send exactly 3 file descriptors, in the same order, in one `SCM_RIGHTS` control message together with the first bytes of the request. This is how the container gets the terminal, files or pipes of the client. If one of them is closed in the client, send `/dev/null` instead.

What the daemon does with each file descriptor:

| Boolean | Container    | Input          | Output and error                                        |
| ------- | ------------ | -------------- | ------------------------------------------------------- |
| true    | any          | Used directly  | Used directly                                           |
| false   | not detached | Used directly  | Used through the supervisor, which also writes the log  |
| false   | detached     | Ignored        | Ignored. The output goes to the log of the container    |

When the response is sent depends on the container:

- If it is detached, when it has started. `result` is 0.
- If it is not detached, when it has exited. `result` is its exit status, which is never negative. If the client disconnects before this, the container is killed.

### Wait for container

The response is only sent when the container exits. If it is not running, it is sent immediately. More than one client can wait for the same container. If the client disconnects, nothing happens to the container.

If the container is removed automatically, the wait command must be sent before it exits.

### Attach to container

The client must send exactly 3 file descriptors, as to start a container. They are the ends of pipes: one to read the input from, and two to write the output and the errors to. The response is sent immediately. After it, the client uses its ends of the pipes, and closes them to leave. The other ends are closed when the container stops.

The container never waits for the client. What does not fit in the pipes is lost.

### Pull image

The daemon downloads the image. The client can send 3 file descriptors, as to start a container. The reason of a failure is written to the third one, and the progress if it is a terminal. If the client disconnects before the response, the download is cancelled.

### Container logs

The client must send exactly 3 file descriptors, as to start a container. The daemon writes the logs to the last two, and then sends the response. If follow is true, this continues until the container stops, or until the client disconnects.

## Responses

A response is this list, always with all the elements:

| Element | Type                   | Description                                       |
| ------- | ---------------------- | ------------------------------------------------- |
| version | uint                   | Version of the protocol. Currently 1              |
| command | uint                   | Same as in the request, or 0 if it is not known   |
| error   | uint                   | One of the errors below                           |
| result  | int                    | Depends on the command, or 0                      |
| string  | string or nil          | Depends on the command, or nil                    |
| strings | list of strings or nil | Depends on the command, or nil                    |

The other elements are only valid if the error is 0. The exception is the failure to create or to start a container: then `string` can have the messages that tell why, also if the error is not 0.

The errors are:

| Error | Meaning                                                                |
| ----- | ---------------------------------------------------------------------- |
| 0     | No error                                                               |
| 1     | The request is malformed, or does not have 3 file descriptors to start |
| 2     | The request uses another version of the protocol                       |
| 3     | The command does not exist                                             |
| 4     | There is no container with this ID                                     |
| 5     | The operation failed. The reason is in the messages of the daemon      |
| 6     | The response is too large                                              |
| 7     | The daemon is out of memory                                            |

There are two levels of failure. If the error is 0, the daemon has executed the command, but the operation itself can still have failed. This is reported in `result`, with the value that the function of the Ocre Library returned. For example, to kill a container that is not running gives error 0 and a `result` that is not 0.

## Versions

The daemon only accepts requests with its own version of the protocol, and there is no negotiation. Any change in the messages must increment `OCRE_IPC_VERSION`. The version is always the first element, so it can be checked before the rest of the message is decoded.

## Example

`ocre create -n hello -e A=1 hello-world.wasm` sends this request:

```text
58 2e                                               frame: 46 bytes
9f                                                  list, indefinite length
   01                                               version 1
   01                                               command 1, create container
   65 68 65 6c 6c 6f                                id "hello"
   70 68 65 6c 6c 6f 2d 77 6f 72 6c 64 2e 77 61 73 6d   image "hello-world.wasm"
   f6                                               runtime nil
   f4                                               detached false
   f4                                               auto_remove false
   f4                                               interactive false
   f6                                               restart nil
   9f ff                                            argv, empty
   9f 63 41 3d 31 ff                                envp, "A=1"
   9f ff                                            capabilities, empty
   9f ff                                            mounts, empty
   9f ff                                            devices, empty
ff                                                  end of the list
```

And receives this response:

```text
4d                                                  frame: 13 bytes
9f                                                  list, indefinite length
   01                                               version 1
   01                                               command 1
   00                                               no error
   00                                               result 0
   65 68 65 6c 6c 6f                                string "hello"
   f6                                               strings nil
ff                                                  end of the list
```

This Python program asks a daemon in the default socket how many containers it has:

```python
import socket

message = bytes([0x83, 1, 4, 0xF6])  # [1, 4, nil]

with socket.socket(socket.AF_UNIX) as s:
    s.connect("/tmp/ocre.sock")
    s.sendall(bytes([0x40 + len(message)]) + message)
    print(s.recv(65538).hex(" "))
```

With one container, it prints `48 9f 01 04 00 01 f6 f6 ff`.
