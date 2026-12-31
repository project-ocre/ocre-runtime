<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Client library

With the client library, your program controls the containers of `ocred`, as the `ocre` command does. The containers belong to `ocred`: this is the [daemon](../../using/modes/daemon.md) on Linux, and the server of the [monolithic mode](../../using/modes/monolithic.md#on-nuttx) on NuttX. So they are still there when your program ends, and the user can see them with `ocre ps`. The client library works on Linux and NuttX. Zephyr has no `ocred`: there, your application has the containers itself.

If your own program should run the containers, without a daemon, use the [Ocre Library](OcreLibrary.md). It has the same functions. So a program can change from one to the other without another source code: only the build is different.

The client library is for C. In another language, use the [control protocol](../../how-it-works/ControlProtocol.md) of `ocred`.

## Add it to the build

### Linux

Follow the page of the [Linux application](CustomLinuxApplication.md), but link the library `OcreClient`, and not `OcreCore`:

```cmake
add_subdirectory(ocre-runtime)

target_link_libraries(app PRIVATE OcreClient)
```

It connects to the control socket `/tmp/ocre.sock`, which is the one of a daemon that was built from the source too. For the daemon of the [package](../../using/Packages.md), give `-DOCRE_SYSTEM_PATHS=ON` to `cmake`, and it is `/run/ocre/ocre.sock`. The user of your program must be in the group `ocre`. The library needs OpenSSL. The `OCRE_SOCKET` environment variable chooses another socket, but then the [daemon](../../using/modes/daemon.md#the-control-socket) has to be run by the same user or by root. It can also be the address of [another computer](../../using/RemoteControl.md), with the variables in the page of [`ocre`](../../using/cli/ocre.md#environment).

### NuttX

All the programs of NuttX are linked together, and `ocred` already has the functions of `ocre/ocre.h`. So the ones of the client begin with `ocre_client_`. You do not have to write this: add this line to the `Makefile` of your application, and `ocre_container_start()` is the one of the client.

```make
CFLAGS += -include $(APPDIR)/system/ocre/generated/client_names.h
```

Without it, the application uses the Ocre Library itself, and then `ocred` cannot run at the same time.

The client library needs `CONFIG_SYSTEM_OCRE_DAEMON`. It is only in the firmware if a program uses it. If nobody needs the `ocre` command, leave it out with `CONFIG_SYSTEM_OCRE_CLI=n`.

## What is different from the Ocre Library

| | Ocre Library | Client library |
|---|---|---|
| Who runs the containers | Your program | `ocred` |
| When your program ends or crashes | The containers end too | The containers keep running, except one that your program has started and [waits for](#a-program-that-waits-for-its-container) |
| `ocre_initialize()` | Adds your [runtime engines](CustomRuntime.md) | Ignores them. `ocred` only has the built-in one |
| `ocre_create_context()` | Opens the working directory that you give | Ignores it. `ocred` has its own one |
| `ocre_destroy_context()` | Ends the containers | Does nothing with the containers. They are kept until they are removed |
| `ocre_context_start_at_boot()`, `ocre_context_stop_containers()` | They are there | They do not exist. `ocred` starts and stops the containers itself |
| `ocre_container_set_input()` | Only on NuttX and Zephyr | Only for the next start, and only for a container that is not detached. Without it, the input is the one of your program |
| `ocre_container_logs()`, `ocre_container_attach()` | Only on NuttX and Zephyr | Yes |
| The [reason of a failure](OcreLibrary.md#why-something-failed) | From the library itself | From `ocred`. If it is not running, or refuses the connection, this is the reason |
| [`cancel_fd`](OcreLibrary.md#cancel-a-call-that-waits) | It can take half a second until the call returns | The call returns at once. If this is right after the start, `ocred` can still be about to start the container, so its status can be `CREATED` for a moment, or the one of its last run. Until it runs, `ocre_container_stop()` and `ocre_container_kill()` fail with `OCRE_ERROR_NOT_RUNNING`, and it starts after them. So look at the status, and try again. If the start fails, you do not get the reason: it is in the log of `ocred`. If the container has already ended and `cancel_fd` can be read, the wait is cancelled, because the answer of `ocred` comes later |
| `ocre_context_pull_image()`, `ocre_context_download_image()` and `ocre_context_login()` | [More is necessary](OcreLibrary.md#images) | Yes. `ocred` downloads the image |
| `ocre_context_load_image()`, `ocre_context_save_image()` | Read and write the file descriptor | Send it to `ocred`, which reads and writes it |

Two more details:

- `struct ocre_container_args` can have file descriptors for the standard streams, but these are only sent to `ocred` in `ocre_container_start()`. Keep them open until then. If they are set, they are also used for detached containers. They are only for the run that you start: what the container writes to them is not in its log, and if it starts again because of its restart policy, it does not have them anymore.
- `ocre_container_attach()` returns -1 if the thread gets `SIGTERM`, `SIGHUP` or `SIGINT`. The handlers that the program has for other signals run after it returns.

### The connection to `ocred`

Each context keeps one connection to `ocred`, from its first request until `ocre_destroy_context()`. If several threads use the context at the same time, each one gets its own connection for its request. You do not have to do anything for this:

- If `ocred` closes the connection because it needs the place for somebody else, the next call opens a new one.
- After a `fork()`, the new process does not use the connection of the old one. It can use the context, and then gets its own connection. The old process should not call `fork()` while one of its threads waits for a container, unless the new process starts another program with `exec()`: otherwise, the new process has a copy of the connection, and `ocred` does not notice that the old one has crashed.
- If a device has restarted since the last call, the next call can fail once with `Lost the connection`. The library does not send the request again by itself, because it does not know if the device has done it.

### A program that waits for its container

`ocre_container_start()` and `ocre_container_start_and_wait()` only return when a container that is not detached has ended. If your program ends or crashes in the meantime, `ocred` kills this container, because nobody waits for it anymore.

With a `cancel_fd` in `ocre_container_start_and_wait()`, `ocred` does not do this, because it cannot know if the call was cancelled or if the program has crashed. The container goes on in both cases, and its output then only goes to its log. So somebody has to stop it, for example with `ocre stop`.
