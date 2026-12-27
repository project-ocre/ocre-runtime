<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Get Started with NuttX

This page is for those who want to build Ocre for NuttX: to try our firmware, or to add Ocre to their own NuttX system.

Ocre runs on [Apache NuttX](https://nuttx.apache.org) in two ways: with the same [`ocre` command](cli/commands.md) as on the other systems, or as a library in your own application.

It is tested in the simulator of NuttX, on an emulated Arm Cortex-M33 and Cortex-A7 in QEMU, and on [real boards](#boards).

## Tools

Use the `nuttx` [Devcontainer](Devcontainers.md). It has the compilers for all the boards. Or use a Linux host with the packages of `.devcontainer/nuttx/Dockerfile`, and the [WASI SDK](NativeBuild.md#wasi-sdk) to build images.

You do not have to install NuttX. The builds here download it, always in the same version.

**On macOS, the build directory must be inside of the container,** such as `/tmp/ocre`. NuttX writes to one library from many processes, and in a directory that Docker shares with macOS, the library is damaged. The build then ends with `undefined reference` for all the programs. The build directory is the last argument of the script. Copy the firmware from there to the shared directory, to flash it.

## Try it

From the root of this repository, build the [firmware](samples/firmware.md#nuttx) sample for the simulator, with an image, and start it:

```sh
git submodule update --init --recursive
src/samples/firmware/nuttx/build.sh -i hello-world sim
build/firmware/nuttx
```

This is the shell of NuttX, with the `ocre` command:

```
nsh> ocre run hello-world.wasm
nsh> ocre ps
```

`poweroff` ends the simulator. [Its page](boards/nuttx/simulator_and_qemu.md) explains how to use the network of your computer, for example to download images. [The page of the programs](programs/nuttx.md) explains what is different from Linux.

## Boards

There is a firmware for these boards. Each page explains how to build and flash it, and how to connect to the board:

| Board | Name in NuttX |
|-------|---------------|
| [Simulator and QEMU](boards/nuttx/simulator_and_qemu.md) | `sim`, `qemu-armv7a` |
| [Pimoroni Pico Plus 2 W](boards/nuttx/pico_plus2_w.md) | `pimoroni-pico-plus-2-w` |
| [Espressif ESP32-S3-DevKitC-1](boards/nuttx/esp32s3_devkitc.md) | `esp32s3-devkit` |

For another board of NuttX, give your own configuration to the [same script](samples/firmware.md#nuttx).

The [mini](samples/mini.md#nuttx) and [demo](samples/demo.md#nuttx) samples are built for the same boards. They are programs that use the Ocre Library, in a firmware without `ocred`.

## Add it to your own system

You need the [NuttX sources](https://nuttx.apache.org/docs/latest/quickstart/install.html), with the `nuttx` and `apps` directories.

**Ocre needs a version that is newer than the release 13.1.** With 13.1.1, it does not build. Until there is a newer release, use the master branch. We test these commits, which are at the top of `src/samples/firmware/nuttx/build.sh`:

| Repository | Commit |
|------------|--------|
| [nuttx](https://github.com/apache/nuttx) | `9ce0720bab6a1258be2e5eaa812bab4df0294776` |
| [nuttx-apps](https://github.com/apache/nuttx-apps) | `957fe41842e4178a7392f0ae54372069386f9661` |

Some corrections are not in NuttX yet, so they are in `nuttx/patches` of this repository. Our own builds apply them. For your system, apply them once. The commands of this section are for a directory that has `nuttx`, `apps`, and this repository as `ocre-runtime`:

```sh
git -C nuttx apply "$PWD"/ocre-runtime/nuttx/patches/nuttx-*.patch
git -C apps apply "$PWD"/ocre-runtime/nuttx/patches/apps-*.patch
```

| Patch | Without it |
|-------|------------|
| `nuttx-readlink.patch` ([24192](https://github.com/apache/nuttx/pull/24192)) | **Containers cannot open files in a file system without symbolic links,** such as littlefs or FAT. This is what most boards have |
| `nuttx-esp-wlan.patch` ([24195](https://github.com/apache/nuttx/pull/24195)) | NuttX crashes when an ESP32 with Wi-Fi receives data |
| `nuttx-gpio-pintype.patch` | A container that wants a [pin](vfs/drivers/gpio.md#names-on-nuttx) in a way that the board does not allow can crash NuttX |
| `nuttx-rp23xx-gpio-edges.patch` | On the RP2350, `edge` does not work for the button |
| `nuttx-bcmf-gpio.patch` | On the Pico Plus 2 W, the [LED](boards/nuttx/pico_plus2_w.md#led-and-button) only works while `wlan0` is up |
| `nuttx-esp32s3-icache.patch` | NuttX can crash at the start on the ESP32-S3. This depends on the configuration |
| `nuttx-esp-rmt-result.patch` | The ESP32-S3 shows two errors at each start, although everything works |
| `nuttx-esp-rmt-errors.patch` | On the ESP32-S3, a container does not get an error if the LED cannot be changed |
| `nuttx-esp-ws2812-open.patch` | On the ESP32-S3, NuttX can crash if another program uses the LED together with a container |
| `nuttx-tcp-fin.patch` ([24240](https://github.com/apache/nuttx/pull/24240)) | If a device has too few buffers when a server closes a connection, the end of the data is lost, and there is no error. For example, a container that uses the network gets less than what the server has sent |
| `nuttx-tcp-pollout.patch` | If a device has no free network buffers at the moment when a program wants to send, the program can wait forever. For example, a login with SSH stops when many packets of other computers arrive |
| `apps-webclient-location.patch` ([4491](https://github.com/apache/nuttx-apps/pull/4491)) | `ocre pull` cannot follow a redirection that does not have the complete URL |
| `nuttx-getopt.patch` ([24204](https://github.com/apache/nuttx/pull/24204)) | The message for an unknown option of `ocre` names a wrong one |
| `nuttx-getopt-plus.patch` | If the value of an option is missing, `ocre` says that the option is invalid |
| `nuttx-local-dontwait.patch` ([24205](https://github.com/apache/nuttx/pull/24205)) | A client that does not read a long answer of `ocred` blocks one of its threads, and `ocred` cannot end |
| `nuttx-signal-termination.patch` | With `CONFIG_SIG_DEFAULT`, Ctrl-C can end a program in the middle of a function of NuttX. Then its files stay open, so the container of `ocre run` continues to run, or the memory is damaged and NuttX crashes |
| `nuttx-syscall-depend.patch` | If you change a header of NuttX, its wrappers for `CONFIG_SIG_SYSCALL_DEFER` are not compiled again |
| `apps-shell-ctrl-c.patch` ([4501](https://github.com/apache/nuttx-apps/pull/4501)) | With a pipe, Ctrl-C only ends the last program |
| `nuttx-spawn-failure.patch` ([21774](https://github.com/apache/nuttx/pull/21774) by dengwenqi) | The files of a program that cannot start stay open. With a pipe, this can happen if the first program ends very early |
| `nuttx-crypto-des.patch` | The crypto of NuttX, which the SSH server needs, always has DES. This adds `CONFIG_CRYPTO_SW_DES`, to leave it out: its license wants an acknowledgement in the advertising of your product |
| `nuttx-task-heap.patch` | With `CONFIG_MM_TASK_HEAP`, NuttX can crash when `ocre` ends |
| `nuttx-local-hangup.patch` | After Ctrl-C in `ocre run`, the container can continue to run, and to read the terminal |
| `apps-redirection.patch` ([4489](https://github.com/apache/nuttx-apps/pull/4489)), `apps-pipeline-files.patch` ([4492](https://github.com/apache/nuttx-apps/pull/4492)) | Some [redirections and pipes](programs/nuttx.md#files-and-pipes) of the shell do not work |
| `nuttx-sim-usrsock.patch` ([24191](https://github.com/apache/nuttx/pull/24191)) | In the simulator, `ocre pull` does not work |
| `apps-dropbear-restart.patch` | If the SSH server is stopped and started again without a restart of the device, NuttX can crash at the next login |
| `nuttx-sim-family.patch` | In the simulator, a container cannot be a server with the [virtual files](vfs/drivers/tcp_server.md) for the network |
| `nuttx-usrsock-cancel.patch` | In the simulator, NuttX stops if a program ends while it waits for the network |

1. Copy the application of Ocre from this repository, and get the sources in it. They need their own directory, because NuttX writes the objects next to the sources:

   ```sh
   cp -r ocre-runtime/nuttx/ocre apps/system/
   git clone --recursive https://github.com/project-ocre/ocre-runtime.git apps/system/ocre/ocre
   ```

   Without the second command, the build downloads the versions of `CONFIG_SYSTEM_OCRE_VERSION` and `CONFIG_SYSTEM_OCRE_WAMR_VERSION`.

2. In `nuttx`, configure your board as usual. Then run `make menuconfig`, and enable "Ocre container runtime" in "Application Configuration", "System Libraries and NSH Add-Ons". It only appears if its [dependencies](#options) are right.

   **Do not enable "Webassembly Micro Runtime" (`CONFIG_INTERPRETERS_WAMR`) in "Interpreters".** This is the same runtime engine, but Ocre brings its own version of it. In one firmware, both would have the same functions. So if it is enabled, "Ocre container runtime" is not in the menu, and NuttX does not tell why.

3. Choose the working directory, for example on a flash or an SD card. It is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`, or an option of `ocred`.

4. To use the command, start `ocred &` in the shell, or in the startup script of NuttX, `/etc/init.d/rcS`.

   To use the library, include `ocre/ocre.h` in your application. The functions are the same on all the systems: check the example in [Linux application](EmbeddingOcre.md), and the [API reference](RenderDocs.md). Only one program can use the library at a time, so do not start `ocred` then.

The [mini](samples/mini.md#nuttx) sample is such an application for NuttX, with its `Kconfig`, `Makefile` and `Make.defs`.

The images have to be in the `images` directory of the [working directory](StateInformation.md). [Writing containers](WritingContainers.md) explains how to build them. The same image runs on Linux, Zephyr and NuttX.

## Options

These options of NuttX are needed:

| Option | Why |
|--------|-----|
| `CONFIG_BUILD_FLAT` | It is the only build that is supported |
| `CONFIG_NET`, `CONFIG_NET_LOCAL`, and `CONFIG_NET_IPv4` or `CONFIG_NET_IPv6` | Input of the containers, and sockets. A network device is not necessary |
| `CONFIG_DEV_URANDOM` or `CONFIG_DEV_RANDOM` | Random numbers |
| `CONFIG_DEV_NULL` | Input of the detached containers. It is enabled if `CONFIG_DEFAULT_SMALL` is not |
| `CONFIG_INTERPRETERS_WAMR` | **It must be disabled**, because Ocre brings its own version of this runtime engine |
| `CONFIG_FS_LOCK_BUCKET_SIZE` | Lock of the working directory. For example, `8` |
| `CONFIG_RR_INTERVAL` | Milliseconds. If it is 0, a container that only computes never lets anything else run. For example, `10` |

And these ones for the `ocre` command:

| Option | Why |
|--------|-----|
| `CONFIG_NET_LOCAL_SCM` | `ocre` gives its terminal to `ocred` |
| `CONFIG_NETUTILS_WEBCLIENT` | `ocre pull` |
| `CONFIG_TTY_SIGINT`, `CONFIG_SIG_DEFAULT` | Ctrl-C ends a program |
| `CONFIG_SIG_SYSCALL_DEFER` | Ctrl-C lets a function of NuttX finish before the program ends. **Without it, NuttX can crash.** It is new, and comes with one of the [patches](#add-it-to-your-own-system) |
| `CONFIG_SCHED_PROCESS_GROUPS` | Ctrl-C ends all the programs of a pipe |
| `CONFIG_MM_TASK_HEAP` | Without it, the memory of a program that Ctrl-C ends is lost. The `ocre` command then has its own memory, with `CONFIG_SYSTEM_OCRE_HEAPSIZE` |
| `CONFIG_NSH_PIPELINE` | [Pipes](programs/nuttx.md#files-and-pipes) |
| `CONFIG_INIT_STACKSIZE`, `CONFIG_SYSTEM_NSH_STACKSIZE` | Stack of the shell: of the first one, and of the ones for pipes. **At least `8192`.** The default is 2 KB, and also 4 KB were not enough: `ps` used 4096 bytes on an ESP32-S3, and NuttX crashed |
| `CONFIG_NSH_MAXARGUMENTS`, `CONFIG_LINE_MAX` | By default, the shell only accepts 7 arguments. For example, `32` and `512` |
| `CONFIG_UART0_RXBUFSIZE`, or the one of your console | If a long command arrives at once, for example because you paste it, what does not fit here is lost. For example, `1024` |

The options for the [SSH server](programs/nuttx.md#ssh) are in `src/samples/firmware/nuttx/ssh.conf`.

For the [network of the containers](WritingContainers.md#capabilities), `CONFIG_OCRE_NETWORKING` enables what they need, also to be a server: `CONFIG_NET_SOLINGER` and `CONFIG_NET_TCP_WRITE_BUFFERS`. The last one uses the buffers of `CONFIG_IOB_NBUFFERS`, and the tests have 128 of them. NuttX has a limit for the connections of all the programs together: `CONFIG_NET_TCP_PREALLOC_CONNS`, which is 8 by default. The virtual files for the network use `CONFIG_NET_TCPBACKLOG` and `CONFIG_NET_TCP_KEEPALIVE`, which they enable. With `CONFIG_NET_LOOPBACK`, a container can use the server of another one in the same device, with the address `127.0.0.1`. Our firmware has it.

`src/samples/firmware/nuttx` has complete configurations: `prj.conf` is for all the boards, and the directory `boards` has a file for each one.

These are the options of Ocre:

| Option | What it is | Default |
|--------|------------|---------|
| `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` | Used by `ocred`, and by `ocre_create_context(NULL)`. The parent directory must exist | `/data/ocre` |
| `CONFIG_OCRE_CONTAINER_STACK_SIZE` | Stack of each thread of a container, in bytes | 8192, or 65536 in the simulator |
| `CONFIG_OCRE_FILESYSTEM` | The `filesystem` [capability](WritingContainers.md#capabilities) | Yes |
| `CONFIG_OCRE_KEEP_CONTAINERS` | The containers are [still there after a restart](programs/nuttx.md#after-a-restart). In your own application, also use [these functions](CustomZephyrApplication.md#containers-after-a-restart), which are the same on Zephyr | Yes, if there is `ocred` |
| `CONFIG_OCRE_NETWORKING` | The `networking` capability | Yes, if there is IPv4 and TCP |
| `CONFIG_OCRE_SHARED_HEAP` | The `ocre:shared_heap` capability | No |
| `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` | Size of that memory, in bytes | 65536 |
| `CONFIG_OCRE_VFS` | [Virtual files](vfs/README.md). It enables `CONFIG_EVENT_FD` | Yes |
| `CONFIG_OCRE_VFS_MAX_FILES` | How many of them each container can open at the same time | 16 |
| `CONFIG_OCRE_VFS_TCP_CLIENT`, `CONFIG_OCRE_VFS_TCP_SERVER`, `CONFIG_OCRE_VFS_NET` | [Virtual files](vfs/README.md#the-drivers) for the network. The last one is also a part of the `networking` capability | Yes, if there is IPv4 and TCP |
| `CONFIG_OCRE_VFS_TCP_SOCKETS`, `CONFIG_OCRE_VFS_TCP_QUEUE` | How many [connections](vfs/drivers/tcp_server.md#limits) each of these files can have at the same time, and how many clients can wait for each server | 5 and 2 |
| `CONFIG_OCRE_WAMR_AOT` | Images that are compiled ahead of time. This was not tested | No |
| `CONFIG_OCRE_CONTAINER_LOG_SIZE` | Log of each container, in bytes. With 0, there are no logs | 4096 |
| `CONFIG_SYSTEM_OCRE_DAEMON` | [`ocred`](programs/nuttx.md), and the [client library](programs/nuttx.md#client-library) | Yes |
| `CONFIG_SYSTEM_OCRE_CLI` | The `ocre` command. Without it, only applications can control `ocred` | Yes |
| `CONFIG_SYSTEM_OCRE_STACKSIZE` | Stack of the `ocre` command, in bytes. In our tests, it used up to 2640 on an ESP32-S3 | 4096, or `CONFIG_DEFAULT_TASK_STACKSIZE` if this is more |
| `CONFIG_SYSTEM_OCRE_HEAPSIZE` | Memory of the `ocre` command, in bytes, in addition to its stack. If a command needs more, it fails with a message: with the default, this is `ocre images` with more than about 50 images | 16384, or 1114112 in the simulator |
| `CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE` | Stack of `ocred`, in bytes. **It needs at least 8192,** and less is not accepted. In our tests, it used up to 2512 on an ESP32-S3, and with the 2048 that NuttX uses by default, it crashed at the start | 8192, or `CONFIG_DEFAULT_TASK_STACKSIZE` if this is more |
| `CONFIG_OCRE_START_DELAY` | How many seconds after the start of `ocred` the containers [start again](programs/nuttx.md#after-a-restart) | 5 |
| `CONFIG_OCRE_MAX_COMMANDS` | How many `ocre` commands can run at the same time | 8 |
| `CONFIG_OCRE_COMMAND_STACK_SIZE` | Stack of the thread that each one of them has in `ocred`, in bytes | 8192, or 65536 in the simulator |

The others are in `nuttx/ocre/Kconfig`, with their help: one for each [driver](vfs/README.md#the-drivers) of the virtual files and their sizes, the path of the socket of `ocred`, its priority, and the levels of the messages.

With `CONFIG_NETUTILS_WEBCLIENT`, there is also `ocre_context_pull_image()`, to download images from your own application.

## Downloads with https

By default, `ocre pull` only supports http. For https, NuttX needs these options, and a source of random numbers in the hardware (`CONFIG_DEV_URANDOM_ARCH`). They are in `src/samples/firmware/nuttx/https.conf`, which our firmware for real boards uses:

| Option | What it is |
|--------|------------|
| `CONFIG_CRYPTO_MBEDTLS` | Mbed TLS, from the NuttX applications |
| `CONFIG_OCRE_DOWNLOAD_HTTPS` | https for `ocre pull` |
| `CONFIG_OCRE_HTTPS_CA_FILES` | The files with the certificates of the authorities that you trust: absolute paths, separated by spaces. Each one is in the PEM or DER format |
| `CONFIG_MBEDTLS_HAVE_TIME_DATE` | Refuse a certificate that has expired. Only enable it if the device sets its clock before it downloads something |
| `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` | `2048` is enough for the requests, and saves memory |

For our firmware, choose the certificates with `-t`. For example, the Devcontainer already has the files of these two, which are the ones for GitHub releases:

```sh
src/samples/firmware/nuttx/build.sh -t /etc/ssl/certs/ISRG_Root_X1.pem -t /etc/ssl/certs/Sectigo_Public_Server_Authentication_Root_E46.pem esp32s3-devkit
```

The certificate of the server and its name are always verified. Without any trusted certificate, every download with https fails. They are part of the firmware, so to change them, the firmware has to be updated. If a server redirects to another one, you need the authorities of both.

**In our firmware, a certificate that has expired is accepted,** because the boards do not know the date after a reset. So if somebody steals the key of an old certificate of your server, it can be used forever.

TLS is not secure if somebody can predict the random numbers. So the option is not there if `/dev/urandom` calculates them (`CONFIG_DEV_URANDOM_XORSHIFT128` and `CONFIG_DEV_URANDOM_CONGRUENTIAL`), as in the simulator and in QEMU. For tests, there is `CONFIG_OCRE_TLS_TEST_RANDOM`. Never use it in a device.

This has a cost: on the Pico Plus 2 W, https needs 169 KB of flash and 10 KB of static RAM. During a download, it needs up to 90 KB of the heap, and half of the 8 KB of a stack in `ocred` (`CONFIG_OCRE_COMMAND_STACK_SIZE`), measured on an ESP32-S3. If you do not need it, disable it in our firmware with a file for `-c` that has this line:

```
# CONFIG_OCRE_DOWNLOAD_HTTPS is not set
```

The [NuttX platform](Platform.md#nuttx) page explains how it works, and what is different from the other systems.
