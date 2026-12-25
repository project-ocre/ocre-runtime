<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Virtual files

A container can have files that are not in any filesystem. A *driver* of Ocre serves them, and decides what happens when they are read or written. The container uses them like any other file, with `open()`, `read()`, `write()` and `poll()`.

```sh
ocre run -D /var/log/app.log=null my-image.wasm
```

In this container, everything that is written to `/var/log/app.log` is discarded.

## Why files

- **Nothing to learn, and nothing to install.** Every programming language can use files. The container does not need a library or a special build.
- **You choose what is behind the path, not the image.** The program opens a path. What this is, is an option of `ocre run`. So the same image works in many places.
- **Easy to test.** On your computer, put a usual file in the same path.
- **The container only gets what you give it.** It does not need a capability for this.

## The first example

The program is in the page of the [driver `null`](drivers/null.md#example). It writes messages to `/var/log/app.log`, and only its result to the output. Save it as `verbose.c`.

1. Compile it with the WASI SDK, which is in the [Devcontainers](../Devcontainers.md):

   ```sh
   /opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o verbose.wasm verbose.c
   ```

2. Get `ocre`. On Linux, [install it](../Packages.md) or [build it](../GetStartedLinux.md#main-ocre-library-and-samples).

   Or use the Zephyr simulator, which also needs Linux. From the root of the repository, build the [firmware](../samples/firmware.md) with the network of your computer, and start it. The commands of the next steps are then for its console:

   ```sh
   west build -p always -b native_sim/native/64 src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
   west build -t run
   ```

3. Give the image to Ocre. In another terminal, start a web server in the directory of `verbose.wasm`:

   ```sh
   python3 -m http.server 8000
   ```

   And download the image from it:

   ```sh
   ocre pull http://127.0.0.1:8000/verbose.wasm
   ```

4. Run it. Nobody needs the messages here, so the driver `null` discards them:

<!-- run: linux, firmware -->

```sh
ocre run --rm -D /var/log/app.log=null verbose.wasm
```

```
The sum is 5050
```

Without the option `-D`, there is no such file:

<!-- run: linux, firmware -->

```sh
ocre run --rm verbose.wasm
```

```
/var/log/app.log: No such file or directory
```

## The drivers

| Driver                                | What the file is                                       | Linux | Zephyr |
|---------------------------------------|--------------------------------------------------------|-------|--------|
| [`null`](drivers/null.md)             | Always empty. It discards what is written              | Yes   | Yes    |

On Linux, all of them are always there. On Zephyr, each one has an [option](#zephyr).

If there is no driver for what you need, [write one](WritingDrivers.md).

## Virtual file, mount or capability

| The container needs | Use |
|---------------------|-----|
| To write to a file that nobody needs | The driver [`null`](drivers/null.md) |
| The network | The capability [`networking`](../WritingContainers.md#network) |
| Its own files | The capability [`filesystem`](../WritingContainers.md#files) |
| A directory that it can write, also shared with others | A mount, [`-v`](../WritingContainers.md#files) |

They can be used together. A container can also have virtual files without any capability.

## Zephyr

Virtual files need `CONFIG_OCRE_VFS`. The [firmware](../samples/firmware.md) sample enables it. Without it, a container with virtual files is not created.

| Option                       | Default                                           |
|------------------------------|---------------------------------------------------|
| `CONFIG_OCRE_VFS`            | No                                                |
| `CONFIG_OCRE_VFS_NULL`       | Yes                                               |
| `CONFIG_OCRE_VFS_MAX_FILES`  | 16 virtual files open at the same time, for each container |

The [limits](../ZephyrConfiguration.md#limits) say what else each container with virtual files needs.

## More

- [Mounting](Mounting.md): paths, options, quotes, errors and security
- [Virtual files in the Ocre Library](Library.md)
- [Writing a driver](WritingDrivers.md)
- [How virtual files work](Internals.md), for who changes Ocre
