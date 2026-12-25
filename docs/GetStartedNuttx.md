<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Get Started with NuttX

Ocre runs on [Apache NuttX](https://nuttx.apache.org) in two ways: with the same [`ocre` command](OcreCli.md) as on the other systems, or as a library in your own application.

It is tested in the simulator of NuttX, and on an emulated Arm Cortex-M33 and Cortex-A7 in QEMU. No test runs on real hardware.

## Try it

You need the `nuttx` [Devcontainer](Devcontainers.md), or a Linux host with the packages of `.devcontainer/nuttx/Dockerfile` and the [WASI SDK](NativeBuild.md#wasi-sdk). From the root of this repository, build the simulator with the configuration of the [end-to-end tests](tests/SystemTests.md#end-to-end-tests), and start it. The first time, this downloads NuttX to the `build` directory:

```sh
git submodule update --init --recursive
tests/system/nuttx/build.sh sim cli
build/nuttx/nuttx
```

This is the shell of NuttX. `ocre_test` creates the working directory with a small image, and `ocred` is the program that runs the containers:

```
nsh> ocre_test
nsh> ocred &
nsh> ocre run cli.wasm out hello
hello
nsh> ocre run -d -n ticks cli.wasm tick
ticks
nsh> ocre logs ticks
tick 001
tick 002
nsh> echo hello | ocre run cli.wasm cat
hello
nsh> ocre kill ticks
ticks
nsh> poweroff
```

The simulator uses the network of your computer. So `ocre pull` can download other images, but only with `http`. [The page of the programs](programs/nuttx.md) explains what is different from Linux.

## Add it to your own system

You need the [NuttX sources](https://nuttx.apache.org/docs/latest/quickstart/install.html), with the `nuttx` and `apps` directories. The versions that we test are at the top of `tests/system/nuttx/build.sh`.

1. Copy the application of Ocre from this repository, and get the sources in it. They need their own directory, because NuttX writes the objects next to the sources:

   ```sh
   cp -r ocre-runtime/tests/system/nuttx/apps/system/ocre apps/system/
   git clone --recursive https://github.com/project-ocre/ocre-runtime.git apps/system/ocre/ocre
   ```

   Without the second command, the build downloads the versions of `CONFIG_SYSTEM_OCRE_VERSION` and `CONFIG_SYSTEM_OCRE_WAMR_VERSION`.

2. In `nuttx`, configure your board as usual. Then run `make menuconfig`, and enable "Ocre container runtime" in "Application Configuration", "System Libraries and NSH Add-Ons". It only appears if its [dependencies](#options) are enabled.

3. Choose the working directory, for example on a flash or an SD card. It is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`, or an option of `ocred`.

4. To use the command, start `ocred &` in the shell, or in the startup script of NuttX, `/etc/init.d/rcS`.

   To use the library, include `ocre/ocre.h` in your application. The functions are the same on all the systems: check the example in [Linux application](EmbeddingOcre.md), and the [API reference](RenderDocs.md). Only one program can use the library at a time, so do not start `ocred` then.

The images have to be in the `images` directory of the [working directory](StateInformation.md). [Writing containers](WritingContainers.md) explains how to build them. The same image runs on Linux, Zephyr and NuttX.

## Options

These options of NuttX are needed:

| Option | Why |
|--------|-----|
| `CONFIG_BUILD_FLAT` | It is the only build that is supported |
| `CONFIG_NET`, `CONFIG_NET_LOCAL`, and `CONFIG_NET_IPv4` or `CONFIG_NET_IPv6` | Input of the containers, and sockets. A network device is not necessary |
| `CONFIG_DEV_URANDOM` or `CONFIG_DEV_RANDOM` | Random numbers |
| `CONFIG_FS_LOCK_BUCKET_SIZE` | Lock of the working directory. For example, `8` |
| `CONFIG_RR_INTERVAL` | Milliseconds. If it is 0, a container that only computes never lets anything else run. For example, `10` |

And these ones for the `ocre` command:

| Option | Why |
|--------|-----|
| `CONFIG_NET_LOCAL_SCM` | `ocre` gives its terminal to `ocred` |
| `CONFIG_NETUTILS_WEBCLIENT` | `ocre pull` |
| `CONFIG_TTY_SIGINT` | Ctrl-C |
| `CONFIG_NSH_PIPELINE` | [Pipes](programs/nuttx.md#files-and-pipes) |
| `CONFIG_NSH_MAXARGUMENTS`, `CONFIG_LINE_MAX` | By default, the shell only accepts 7 arguments. For example, `32` and `512` |
| `CONFIG_UART0_RXBUFSIZE`, or the one of your console | If a long command arrives at once, for example because you paste it, what does not fit here is lost. For example, `1024` |

For the [network of the containers](WritingContainers.md#capabilities), `CONFIG_OCRE_NETWORKING` enables what they need, also to be a server: `CONFIG_NET_SOCKOPTS`, `CONFIG_NET_SOLINGER` and `CONFIG_NET_TCP_WRITE_BUFFERS`. The last one uses the buffers of `CONFIG_IOB_NBUFFERS`, and the tests have 128 of them. NuttX has a limit for the connections of all the programs together: `CONFIG_NET_TCP_PREALLOC_CONNS`, which is 8 by default.

`tests/system/nuttx/configs` has the complete configuration of the tests, for all the boards and for each one.

These are the options of Ocre:

| Option | What it is | Default |
|--------|------------|---------|
| `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` | Used by `ocred`, and by `ocre_create_context(NULL)`. The parent directory must exist | `/data/ocre` |
| `CONFIG_OCRE_CONTAINER_STACK_SIZE` | Stack of each thread of a container, in bytes | 8192, or 65536 in the simulator |
| `CONFIG_OCRE_FILESYSTEM` | The `filesystem` [capability](WritingContainers.md#capabilities) | Yes |
| `CONFIG_OCRE_NETWORKING` | The `networking` capability | Yes, if there is IPv4 and TCP |
| `CONFIG_OCRE_SHARED_HEAP` | The `ocre:shared_heap` capability | No |
| `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` | Size of that memory, in bytes | 65536 |
| `CONFIG_OCRE_VFS` | [Virtual files](vfs/README.md). It enables `CONFIG_EVENT_FD` | Yes |
| `CONFIG_OCRE_VFS_MAX_FILES` | How many of them each container can open at the same time | 16 |
| `CONFIG_OCRE_WAMR_AOT` | Images that are compiled ahead of time. This was not tested | No |
| `CONFIG_OCRE_CONTAINER_LOG_SIZE` | Log of each container, in bytes. With 0, there are no logs | 4096 |
| `CONFIG_SYSTEM_OCRE_DAEMON` | The `ocred` and `ocre` programs | Yes |
| `CONFIG_OCRE_MAX_COMMANDS` | How many `ocre` commands can run at the same time | 8 |
| `CONFIG_OCRE_COMMAND_STACK_SIZE` | Stack of each one of them in `ocred`, in bytes | 8192, or 65536 in the simulator |

With `CONFIG_NETUTILS_WEBCLIENT`, there is also `ocre_context_pull_image()`, to download images from your own application.

The deprecated `ocre:api` capability is not available.

The [NuttX platform](PlatformNuttx.md) page explains how it works, and what is different from the other systems.
