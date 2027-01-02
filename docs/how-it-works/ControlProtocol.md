<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Control protocol

Programs such as `ocre` control the containers with this protocol, over the socket of `ocred`, on [Linux](../using/modes/daemon.md) and on [NuttX](../using/modes/monolithic.md#on-nuttx). On Linux, the [supervisor](#supervisors) of each container speaks it too, on its own socket. The [architecture](Architecture.md) explains what they do.

You need this page to write a client in another language. A program in C uses the [client library](../building/application/ClientLibrary.md), which has the same functions as the Ocre Library.

It is the same protocol on both systems. What is different on NuttX is [below](#nuttx).

You can try it in a shell of Linux:

```sh
printf 'ocre 1 containers\n\n' | nc -N -U /run/ocre/ocre.sock
```

With `-N`, `nc` tells the daemon that there is no other request. Without it, both would wait for the other one.

## Connection

Normally, the daemon listens on a local socket, `AF_UNIX` and `SOCK_STREAM`:

| Daemon                  | Path                  |
| ----------------------- | --------------------- |
| [Package](../using/Packages.md)  | `/run/ocre/ocre.sock` |
| Build from the source   | `/tmp/ocre.sock`      |
| `ocred -H PATH`         | `PATH`                |
| NuttX                   | `/var/run/ocre.sock`, or `CONFIG_OCRE_SOCKET_PATH` |

With `ocred -H tcp://HOST:PORT`, or with `CONFIG_OCRE_REMOTE` on NuttX and Zephyr, it is a TCP connection with the same messages. There, a request that needs files has to use [`streams=inside`](#streams-inside-the-connection). [Remote control](../using/RemoteControl.md) tells who can use it.

With `ocred -K`, there is TLS in this connection:

- The version is 1.3, the cipher suite is `TLS_AES_128_GCM_SHA256`, and there are no certificates.
- The key is an external pre-shared key with an ephemeral key exchange (`psk_dhe_ke`). Its identity is the name in the key file, and the hash is SHA-256.
- There is no early data and no session to resume.

For example, `openssl s_client -tls1_3 -psk_identity NAME -psk KEY` can connect to it. A client that does not use TLS there gets the error `failed`, without encryption.

A connection is for one request after the other:

1. The client connects and sends a request.
2. The daemon sends the answer.
3. The client sends the next request, or closes the connection. After a request with [`streams=inside`](#streams-inside-the-connection) on the local socket of Linux, the daemon closes it.

Always wait for the complete answer before you send the next request. What comes before that can be lost. To send several requests at the same time, use several connections. Only a request with [`streams=inside`](#streams-inside-the-connection) takes something after it.

You can shut down your side of the connection after the last request. But if you close it, you do not want the answer anymore. What happens then is in the [list of requests](#requests). With TCP, do not shut down your side, and close the connection when you do not need it anymore. The side that closes first has to remember the connection for some time, and a small device only has a few of them.

### When the daemon closes the connection

There is no limit for how long you keep a connection without a request. But the daemon can close it at any time between two requests: when it ends, or when somebody else needs the [place](#limits). Then it usually closes the one that had no request for the longest time.

- If you need more than a second to read an answer, it can also be yours. You still get all of this answer, but then maybe only the end of the connection.
- On Linux, it can also be a new connection whose first request is on the way.

Before the daemon closes the connection, it sends an answer that nobody has asked for:

```text
ocre 1 error closing

```

If you get this, the daemon did not read your last request, also if you have already sent it. So connect again, and send it again.

- If this happens several times in a row, stop: `ocre` tries it 5 times.
- With [`streams=inside`](#streams-inside-the-connection), this can also be the second answer, if the daemon ends. Then only send the request again if you still have the whole input.
- If the connection ends without this answer, do not send the request again by yourself, because the daemon could have done it.

The daemon also closes the connection after an answer with the error `malformed`, `version`, `unknown_request`, `unknown_field`, `too_large` or `busy`, because it did not read everything that you have sent. In TCP connections, it first gives you half a second to do it.

There are no passwords. On Linux, the permissions of the socket decide who can connect: the user of the daemon, root, and the group of `ocred -G`. Whoever can connect can run containers, and mount directories with the permissions of the daemon.

On Linux, a client must check who listens before it sends its files, with `SO_PEERCRED`. Any user can create a socket in `/tmp`. Trust your own user and root. At `/run/ocre/ocre.sock`, also trust the owner of `/run/ocre`, if others cannot write there.

## Messages

A message is lines of text. Each line ends with a line feed (byte 10). An empty line ends the message.

```text
ocre 1 create
id=web
image=ghcr.io/user/server:1.0
detached=1
arg=--name
arg=two words
env=TEXT=first line\nsecond line

```

- The first line of a request is `ocre`, the version of the protocol, and the name of the request, with one space between them.
- The first line of an answer is `ocre`, the version, and `ok`, or `error` and a reason.
- Each other line is a field: a name, `=`, and the value. The name ends at the first `=`.
- A value can have any byte except zero. Write a line feed as `\n`, and `\` as `\\`. No other byte is special, and no other character can follow a `\`.
- A field can be there more than once if it is a list. Then the order counts. Otherwise the order has no meaning.
- `1` is yes. Leave the field out for no.
- A field that is left out has its default.

## Version

This page describes version 1.

- The client sends the version that it wants to use. If the daemon can use it, the answer has the same version.
- If not, the answer is `error version`, with the version of the daemon in the first line, and a message that names both. A client that also knows this version can send the request again.
- A client that does not know the version of an answer must stop, and tell the user both versions.

```text
client  ocre 2 containers

daemon  ocre 1 error version
        message=ocred speaks version 1 of the protocol, and the client speaks version 2

```

The first line, the fields, the empty line, and `error version` never change. So each pair can find out that it does not match.

## Requests

"Files" means that the request needs [three file descriptors](#file-descriptors), or [`streams=inside`](#streams-inside-the-connection). A daemon refuses them for the others.

| Request            | Fields                       | Files | Answer                                  | If the client closes the connection    |
| ------------------ | ---------------------------- | ----- | --------------------------------------- | -------------------------------------- |
| `info`             |                              |       | `version` of Ocre, and `workdir`        |                                        |
| `containers`       | `id`: only this one          |       | For each container: `id`, `image`, `status`, `detached`. The oldest is first. Without any container, no fields | |
| `create`           | [below](#create)             |       | `id`, and `warning` for each warning    |                                        |
| `start`            | `id`, `direct_stdin`, `direct_stdout`, `direct_stderr`, `keep`, `streams`, `terminal_stdout`, `terminal_stderr` | yes | [below](#start)                 | A container that is not detached is killed, except with `keep` |
| `wait`             | `id`                         |       | `exit_code` or `signal`, when the container ends | Nothing                       |
| `stop`             | `id`, `wait`                 |       | At once, or with `wait`, when the container has ended | With `wait`, the container is not killed anymore |
| `kill`             | `id`, `wait`                 |       | At once, or with `wait`, when the container has ended | Nothing                  |
| `pause`, `unpause` | `id`                         |       | When it is done                         |                                        |
| `remove`           | `id`                         |       | When it is done                         |                                        |
| `attach`           | `id`, `terminal`, `keys`, `streams` | yes | [below](#attach)                        | The container keeps running            |
| `logs`             | `id`, `follow`, `streams`    | yes   | When everything is written. With `follow`, when the container ends | The daemon stops writing |
| `images`           | `name`: only this one        |       | For each name of an image: `name`, `digest`, `platform`, `size` in bytes, `created`. An image without a name has an empty `name`, and a file of a version before 0.9.0 has no `digest` | |
| `inspect_image`    | `name`                       |       | All the [fields](../using/cli/ocre.md#ocre-image-inspect) of the image | |
| `pull`             | `name`, `plain_http`, `if_registry`, `platform`, `streams`, `terminal_stderr` | yes | `digest`, after a `name` if the image got one, and `warning` for each warning, when the image is complete | The download is cancelled |
| `load`             | `name`, `url`, `platform`, `streams`, `terminal_stderr`, all optional | yes | [below](#load-and-save) | [Usually nothing is stored](#load-and-save) |
| `save`             | `name`, a list. `streams`     | yes   | When everything is written              | The daemon stops writing               |
| `tag_image`        | `name`, `new_name`           |       | When it is done                         |                                        |
| `remove_image`     | `name`                       |       | When it is done                         |                                        |
| `prune_images`     | `all`, `dry_run`, both optional |    | As for `images`, for each image that was removed, also after a failure | |
| `volumes`          |                              |       | For each volume: `name`                 |                                        |
| `remove_volume`    | `name`                       |       | When it is done                         |                                        |
| `login`            | `registry`, `user`, `password` |     | When the registry has accepted it       |                                        |
| `logout`           | `registry`                   |       | When it is done                         |                                        |

The `id` or the `name`, and the `new_name`, must be there, except where it says "only this one" or "optional". The `name` of an image that is here can also be its [digest](../using/Images.md#use-a-digest). `images` with a `name`, and `containers` with an `id`, fail if it does not exist. `create` fails with `exists` if there is a container with this `id`, and with `not_found` if there is no such image. This request never downloads an image: send `pull` before, as the commands `ocre create` and `ocre run` do.

In a list, the first field of the answer in the table begins the next entry.

`status` is `created`, `running`, `paused`, `exited`, `stopped` or `error`. A container that ended by itself is `exited`, and one that ended after `stop` or `kill` is `stopped`. Accept other words too.

A container that has ended has either `exit_code`, from 0 to 255, or `signal`: 6 for an error in the container, 9 if it was killed, and 15 if it was stopped. It can also be another signal of the system that ended its process.

`wait` is a number of milliseconds. After this time, `stop` kills the container. For `kill`, the number has no meaning. If a container has not ended 10 seconds after it was killed, the answer is `error failed`. This is only about the current run: if somebody else starts the container again as soon as it has ended, the new run is not killed. If the connection is lost before the answer, the client does not know if the container has ended.

`follow`, `plain_http`, `if_registry`, `all` and `dry_run` can only be `1`. With `if_registry`, `pull` does nothing and succeeds, without a `digest` in the answer, if the `name` has no registry, and there is no [default one](../using/Images.md#a-default-registry) or an image here has exactly this name. So a client can send it if `create` has failed with `not_found`. If the `name` has a registry, `pull` always asks it. The daemon never writes a `password` to its log, and refuses `login` if the connection is not local and not encrypted. `logs`, `pull` and `save` do not read the first file. `pull`, and `load` with a `url`, write the progress to the third one, if it is a terminal.

### create

These are the same names as in the [`config` file](StateInformation.md#settings-of-a-container) of a container. Only `image` must be there.

| Field         | Meaning                                                           |
| ------------- | ----------------------------------------------------------------- |
| `id`          | Name of the container. Without it, the daemon chooses one         |
| `image`       | Name of the image, or its digest                                  |
| `runtime`     | The runtime engine, as in the option `-r`                         |
| `detached`    | `1` if `start` does not wait for the end of the container         |
| `auto_remove` | `1` to remove the container when it ends, or if it fails to start |
| `interactive` | `1` to keep the input of a detached container open, for `attach`  |
| `restart`     | The restart policy, as in the option `--restart`                  |
| `entrypoint`  | Another program of the image, as in the option `--entrypoint`     |
| `arg`         | An argument, without the name of the program. A list              |
| `env`         | An environment variable, as `NAME=value`. Only `NAME` removes the one of the image. A list |
| `capability`  | As in the option `-k`. A list                                     |
| `mount`       | As in the option `-v`. A list                                     |
| `device`      | As in the option `-D`. A list                                     |
| `no_need`     | As in the option `--no-need`. A list                              |

The options are in the [reference of the commands](../using/cli/ocre.md#ocre-container-create).

If the image needs more than what is given, the answer is `error failed`, with a `message` for each line of the [list](../using/Images.md#what-an-image-needs). `warning` in the answer is a text for the user, without the word `Warning:` at the beginning.

The option `--pull` of `ocre create` and `ocre run` is not a part of the protocol. The client does it: with `missing`, it asks with `images` if the image is here, and sends `pull` if not. With `always`, it always sends `pull` first. The client does not know if the daemon has a default registry for a name such as `hello:1.0`, so it always adds `if_registry=1` here.

### load and save

`load` reads the first file, which is a tar file with the [layout of OCI](../containers/ImageFormat.md#words). It only reads forward, so this can be a pipe. With `url`, the daemon downloads the file itself, and does not read the first one. With `name`, the image gets this name, and not the one in the file. The answer has a `name` and a `digest` for each image that was stored, and `warning` for each warning.

The daemon stores the images one after the other. If one fails, the ones before it stay, and the answer has their `name` together with the `message`.

If the client closes the connection while the daemon reads the file, the daemon stops. Usually, nothing is stored then. But the file can already be complete, and `ocred` on NuttX always finishes a download. So a client that has lost the connection does not know the result, and has to ask with `images`.

`save` writes such a file to the second one, for the images in `name`. If it fails in the middle, the file is not complete, and the client should remove it.

### start

- A detached container: the answer comes when it has started, without fields. The files are not used.
- Any other container: it reads the first file, and writes to the others. The answer comes when it has ended, with `exit_code` or `signal`. Before the answer, everything is written.

With `direct_stdin=1`, `direct_stdout=1` or `direct_stderr=1`, the container uses this file itself, also if it is detached, and the output is not in the log.

If the client closes the connection before the answer, a container that is not detached is killed. With `keep=1`, it goes on, as if it was detached. From then on, its output only goes to the log, except for the files that it uses itself. The daemon cannot know why the connection was closed. So the container also goes on if the client ends or crashes, and then somebody has to stop it. The client does not get an answer, so it does not know if the container could start.

### attach

The daemon writes the new output to the files, and sends the first file to the container if it is detached and `interactive`. The answer comes when the container ends, or with `left=1` if the user has left it running. What does not fit in the files is lost, because the container never waits for you.

If the input is a terminal, the client must turn off the echo, the lines and the signals of the keys, and send `terminal=1`. Then the daemon looks for the keys to leave. `keys` has them, such as `ctrl-x,d`, which is also the default. Ctrl-C kills the container, and Ctrl-D ends its input. After the answer, the client restores its terminal.

If your program is in the background, do not send its terminal, because the daemon would get the keys of somebody else. Send `/dev/null`. The same happens if something stops your program with a signal while it is attached: the daemon still reads the terminal.

Until the daemon looks at the terminal, the keys and Ctrl-C do nothing. So if the daemon does not answer, only a signal to the client helps.

## File descriptors

These are the standard input, output and error. Send exactly three, in this order, in one `SCM_RIGHTS` message together with the first byte of the request. If one of them is closed, send `/dev/null`.

The daemon never closes your files, only its own copies, before it sends the answer. If nobody reads a pipe or a terminal that you send, the container waits, but the daemon still answers all the requests. Your files can block or not: the daemon does not need `O_NONBLOCK`, and does not change it.

## Streams inside the connection

A client that cannot send file descriptors, for example because the connection is forwarded by SSH, sends the field `streams=inside` instead. Then the three streams travel in the connection. This is possible on Linux, and in TCP connections.

1. The client sends the request.
2. The daemon answers `ok`. This `ok` only means that the request is accepted. An error is already the answer, and nothing follows it.
3. Both sides send blocks.
4. The daemon sends the answer to the request, which has the same format as always. After it, the daemon sends no blocks.
5. In a TCP connection, the client can send the next request. If the daemon still gets blocks for the last one before it, it ignores them. But finish the block that you have begun. On the local socket of Linux, the daemon closes the connection after the answer, [with `error closing`](#when-the-daemon-closes-the-connection). So connect again for the next request.

A block is a line that ends with a line feed. After `data`, the bytes follow, without anything at their end. `STREAM` is 0 for the standard input, 1 for the output, and 2 for the error.

| Block              | From                  | Meaning                                                                |
| ------------------ | --------------------- | ---------------------------------------------------------------------- |
| `data STREAM SIZE` | Whoever has the data  | SIZE bytes of this stream follow                                       |
| `more STREAM SIZE` | Whoever gets the data | You can send this many bytes more. At the start, it is zero            |
| `end STREAM`       | Whoever has the data  | This was all of it                                                     |
| `end STREAM`       | Whoever gets the data | Nobody reads this anymore. For the container, it is like a closed pipe |

- Only allow as much as you have space for. Then you can always read the connection, and a stream that nobody reads does not stop the others.
- The answer also ends the output. Everything that the container has written comes before it.
- If you do not have the end of the answer, the connection was lost, and you do not know the result.
- Do not shut down your side of the connection. This is the same as closing it.
- SIZE is at least 1. All that you can send at some time is at most 1048576. If anything is not as described here, the other side closes the connection.
- A container that is detached does not use its input. So send nothing, because it would be lost.
- `direct_stdin`, `direct_stdout` and `direct_stderr` are not possible.

With `terminal_stdout=1` or `terminal_stderr=1`, you tell that this output goes to a terminal. Then the container writes each line at once, and `pull` and `load` with a `url` show their progress.

`echo hello | ocre start web` could look like this. The lines are in the order in which they are sent:

```text
client  ocre 1 start
        id=web
        streams=inside

daemon  ocre 1 ok

        more 0 16384
client  more 1 16384
        more 2 16384
        data 0 6
        hello
        end 0
daemon  data 1 11
        Got: hello
        end 1
        end 2
        ocre 1 ok
        exit_code=0

```

## Errors

```text
ocre 1 error not_found
message=There is no local image 'other:1.0'. To download one, give the full name, such as ghcr.io/user/other:1.0

```

`message` is the reason for the user, in one sentence. The `ocre` command prints it after what it wanted to do: `Failed to create container: There is no local image 'other:1.0'. ...`. It can be there more than once, one for each line. Do not write control characters from it to a terminal. The texts can change in any version. A program must only use the reason:

| Reason            | Meaning                                                               |
| ----------------- | --------------------------------------------------------------------- |
| `malformed`       | This is not a valid message, or the number of files is wrong          |
| `version`         | The daemon does not speak this version                                |
| `unknown_request` | The daemon is older than the client. The message has the name         |
| `unknown_field`   | The same, for a field                                                 |
| `too_large`       | The request is larger than the limit                                  |
| `busy`            | Too many requests are waiting, or too many clients are attached to the container |
| `closing`         | The daemon closes the connection, and did not read a request. [Connect again](#when-the-daemon-closes-the-connection) |
| `not_found`       | There is no such container, image or volume                           |
| `exists`          | There is already a container or an image with this name               |
| `in_use`          | The container is running, or a container uses the image or the volume |
| `not_running`     | Only a running container can do this                                  |
| `failed`          | Everything else. Treat an unknown reason in the same way              |

## Limits

| What                                               | Linux                                           | NuttX |
| -------------------------------------------------- | ----------------------------------------------- | ----- |
| Size of a request                                  | 65535 bytes                                     | 4096 bytes |
| Size of an answer                                  | None                                            | None |
| Time to send the request, and to read the answer   | 10 seconds each                                 | 10 seconds each |
| Connections                                        | 1024                                            | `CONFIG_OCRE_MAX_COMMANDS`, which is 8 |
| TCP connections                                    | 64, which are a part of the 1024                | `CONFIG_OCRE_REMOTE_MAX_CLIENTS`, which is 2. While one has a request, it also needs one of the others |
| Requests at the same time                          | One for each connection, but only 512 can wait for a container | One for each connection |
| Clients that are attached to a container           | 16                                              | None of its own |

There is no limit for how long a request waits. A connection that had a request before does not keep others away: if all the places are taken, the daemon [closes it](#when-the-daemon-closes-the-connection). A new connection keeps its place until its first request, but only for the time below.

If the request takes longer than 10 seconds to arrive, the daemon closes the connection without an answer. For the first request of a TCP connection, and on NuttX for the first one of each connection, this time begins when you connect. With a key, there are 5 seconds for the encryption, and the 10 seconds begin after it. Otherwise, the time begins with the first byte. If it is too large, the daemon answers before it has read all of it. So the client can get an error while it sends, and can still read the answer `too_large`.

## How it can grow

A new request, a new field and a new reason do not change the version. An old daemon refuses what it does not know, and says its name. Only a capability that does not exist is ignored. A client must ignore the fields of an answer that it does not know. The version only changes if something that exists gets another meaning.

A new request or a new field can also change what follows on the connection, as [`streams=inside`](#streams-inside-the-connection) does. Send such data only after the answer `ok`: an older daemon refuses the request, and says why.

The containers that run keep their supervisor when `ocred` is updated. So if there is a version 2, the daemon must still speak version 1 to these [supervisors](#supervisors).

## Example

`ocre run -n web ghcr.io/user/server:1.0 --port 80` sends three requests on one connection, if the image is here:

```text
client  ocre 1 images
        name=ghcr.io/user/server:1.0

daemon  ocre 1 ok
        name=ghcr.io/user/server:1.0
        digest=sha256:4f1d6c1fb1a6b7e3a5d0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f6
        platform=wasip1/wasm
        size=27648
        created=1970-01-01T00:00:00Z

client  ocre 1 create
        id=web
        image=ghcr.io/user/server:1.0
        arg=--port
        arg=80

daemon  ocre 1 ok
        id=web

client  ocre 1 start                  with 3 file descriptors
        id=web

        ... the container runs, and writes to the files ...

daemon  ocre 1 ok
        exit_code=0

```

`ocre logs -f web`. The user types Ctrl-C, so the client ends, and the connection with it:

```text
client  ocre 1 logs                   with 3 file descriptors
        id=web
        follow=1

        ... the daemon writes to the files ...

client  closes the connection
```

A client in Python, with a connection for each request:

```python
import socket

def escape(text):
    return text.replace("\\", "\\\\").replace("\n", "\\n")

def unescape(text):
    # A zero byte is never in a message
    return text.replace("\\\\", "\0").replace("\\n", "\n").replace("\0", "\\")

def call(request, *fields, fds=(), path="/run/ocre/ocre.sock"):
    """Sends a request. Returns the fields of the answer, as a list of (name, value)"""
    lines = [f"ocre 1 {request}"] + [f"{name}={escape(value)}" for name, value in fields]
    data = ("\n".join(lines) + "\n\n").encode()
    with socket.socket(socket.AF_UNIX) as s:
        s.connect(path)
        sent = socket.send_fds(s, [data], fds) if fds else 0
        s.sendall(data[sent:])
        answer = b""
        while not answer.endswith(b"\n\n"):
            part = s.recv(4096)
            if not part:
                raise ConnectionError("ocred closed the connection")
            answer += part
    first, *lines = answer.decode()[:-2].split("\n")
    fields = [(name, unescape(value)) for name, _, value in (line.partition("=") for line in lines)]
    if first != "ocre 1 ok":
        raise RuntimeError(first + "".join(f"\n{value}" for name, value in fields if name == "message"))
    return fields

for name, value in call("containers"):
    print(name, value)
```

A real client also checks who listens, as described above.

## NuttX

There, the containers are threads of `ocred`, and a device has less memory and no users. So this is different, besides the [limits](#limits):

- [`streams=inside`](#streams-inside-the-connection) is only possible in a TCP connection, and not on the socket.
- Every program of the firmware can connect to the socket, and there is nothing to check.
- `attach`: if the first file is a terminal and its connection is lost, the request ends. After Ctrl-D, the container cannot read anything more until it starts again, also from the other clients.
- `start`, `wait` and `logs`: if a terminal is lost, `ocred` does not notice it. The request only ends if your program closes the connection to the socket, or if a container without `-d` reads the terminal.
- `pull`, and `load` with a `url`: if you close the connection, `ocred` still finishes the download.

On Zephyr, the `ocre` command sends the same messages to the server in the [firmware](../building/application/CustomZephyrApplication.md#the-ocre-command). But the connection is only in the memory of the firmware, not a socket, so other programs cannot use it. The limits are the ones of NuttX, but `CONFIG_OCRE_MAX_COMMANDS` is 4 by default. A container cannot use the files of a command itself, so `start` fails with `direct_stdin`, `direct_stdout` or `direct_stderr`.

## Supervisors

On Linux, the daemon and the [daemonless](../using/modes/daemonless.md) program use the same messages to talk to the supervisor of a container. It only knows its own container, and the requests for a container that is running. There, the files of `attach` are pipes, and the answer comes at once, with `input=1` if the container takes the input. This socket is internal, and can change.

The code is in `src/ipc`: `protocol.h` has the messages, `channel.h` sends and receives them, and `transport.h` has the local socket. For the remote control, there are `tcp.h`, `remote.h`, `address.h` and `key.h`.
