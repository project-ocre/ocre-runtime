<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Changes in NuttX

This page is for anyone who builds Ocre with NuttX. It lists the corrections that are not in the version of NuttX that we use, and what happens without them. Our [build script](../building/Nuttx.md#the-build-script) applies all of them. The same page for the other system is the one for [Zephyr](ChangesInZephyr.md).

## The version

**Ocre needs a version that is newer than the release 13.1.** With 13.1.1, it does not build. Until there is a newer release, we use the commits of the master branch that are in the [build script](../building/Nuttx.md#the-build-script).

## The patches

They are in `nuttx/patches` of this repository. For [your own system](../building/application/CustomNuttxApplication.md), apply them once:

| Patch | Without it |
|-------|------------|
| `nuttx-gpio-pintype.patch` ([24216](https://github.com/apache/nuttx/pull/24216)) | A container that wants a [pin](../using/vfs/drivers/gpio.md#names-and-ports-on-nuttx) in a way that the board does not allow can crash NuttX |
| `nuttx-bcmf-gpio.patch` | On the Pico Plus 2 W, the [LED](../building/boards/nuttx/pico_plus2_w.md#led-and-button) only works while `wlan0` is up |
| `nuttx-esp32s3-icache.patch` | NuttX can crash at the start on the ESP32-S3. This depends on the configuration |
| `nuttx-esp-rmt-errors.patch` ([24218](https://github.com/apache/nuttx/pull/24218)) | On the ESP32-S3, a container does not get an error if the LED cannot be changed |
| `nuttx-esp-ws2812-open.patch` ([24218](https://github.com/apache/nuttx/pull/24218)) | On the ESP32-S3, NuttX can crash if another program uses the LED together with a container |
| `nuttx-esp-mbedtls-threading.patch` ([24766](https://github.com/apache/nuttx/pull/24766)) | With `CONFIG_MBEDTLS_THREADING_C`, which the [remote control](../building/application/NuttxConfiguration.md#remote-control) needs, NuttX does not build for the ESP32-S3 with Wi-Fi |
| `nuttx-tcp-fin.patch` ([24240](https://github.com/apache/nuttx/pull/24240)) | If a device has too few buffers when a server closes a connection, the end of the data is lost, and there is no error. For example, a container that uses the network gets less than what the server has sent |
| `nuttx-tcp-bindtodevice.patch` ([24241](https://github.com/apache/nuttx/pull/24241)) | A container can use the [other network interfaces](../using/vfs/drivers/tcp_server.md#one-network-interface) too, although the option `interface` names one |
| `nuttx-tcp-pollout.patch` ([24262](https://github.com/apache/nuttx/pull/24262)) | If a device has no free network buffers at the moment when a program wants to send, the program can wait forever. For example, a login with SSH stops when many packets of other computers arrive |
| `nuttx-udp-unread.patch` ([24335](https://github.com/apache/nuttx/pull/24335)) | If a program does not read its UDP socket, the packets for it take all the network buffers. Then nothing else can use the network |
| `nuttx-rp2-wifi-down.patch` ([24336](https://github.com/apache/nuttx/pull/24336)) | On the Pico Plus 2 W, `ifdown wlan0` stops the whole device, or the network does not work after the next `ifup wlan0` |
| `nuttx-rp2-wifi-load.patch` ([24359](https://github.com/apache/nuttx/pull/24359)) | On the Pico Plus 2 W, the network can stop for up to a minute if many packets arrive at the same time |
| `nuttx-rp2-wifi-size.patch` ([24736](https://github.com/apache/nuttx/pull/24736)) | On the Pico Plus 2 W, the whole device can stop if it gets and sends a lot at the same time |
| `nuttx-dirfd-type.patch` ([eae229c9](https://github.com/apache/nuttx/commit/eae229c9), [b3d2669e](https://github.com/apache/nuttx/commit/b3d2669e)) | `openat()` and the similar functions accept a file that is not a directory, and use a wrong path |
| `nuttx-open-nofollow.patch` ([24764](https://github.com/apache/nuttx/pull/24764)) | `open()` with `O_DIRECTORY` ignores `O_NOFOLLOW` for the last part of the path |
| `nuttx-tmpfs-directory-path.patch` (also in the master branch) | In a tmpfs, `openat()`, `unlinkat()` and the similar functions use the old path of an open directory after it was renamed |
| `nuttx-gpio-register.patch` | If the board has no interrupt left for a pin, the container is refused. But the next one that wants the same pin never gets a change, also if there is an interrupt again |
| `nuttx-gpio-pull.patch` | A pin with an interrupt always has a resistor that pulls it down, so a button that connects it to the ground does not work. An [output](../using/vfs/drivers/gpio.md#names-and-ports-on-nuttx) that is active when it is low gets a short pulse when the container is created. This also adds the resistors to the pins of the simulator |
| `nuttx-rp23xx-ioexpander.patch` | On the Pico Plus 2 W, a container cannot choose if a pin is an input or an output |
| `nuttx-path-too-long.patch` | If a path is too long, `openat()`, `unlinkat()` and the similar functions use its beginning, which is the path of another file |
| `nuttx-getopt-optind.patch` | For a wrong option after another one, `ocre` can name the option before it |
| `nuttx-getopt-plus.patch` ([24317](https://github.com/apache/nuttx/pull/24317)) | If the value of an option is missing, `ocre` says that the option is invalid |
| `nuttx-qemu-bss.patch` ([24765](https://github.com/apache/nuttx/pull/24765)) | Depending on the size of the firmware, [QEMU](../building/boards/nuttx/qemu.md) needs 8 GB of memory |
| `nuttx-signal-termination.patch` (a part of it in [24265](https://github.com/apache/nuttx/pull/24265) and [24266](https://github.com/apache/nuttx/pull/24266)) | With `CONFIG_SIG_DEFAULT`, Ctrl-C can end a program in the middle of a function of NuttX. Then its files stay open, so the container of `ocre run` continues to run, or the memory is damaged and NuttX crashes |
| `nuttx-mksyscall-parallel.patch` ([24320](https://github.com/apache/nuttx/pull/24320)) | With `CONFIG_SIG_SYSCALL_DEFER`, `make -j` can stop with "Permission denied" |
| `nuttx-wrapsymbol-flags.patch` ([24320](https://github.com/apache/nuttx/pull/24320)) | With `CONFIG_SIG_SYSCALL_DEFER`, NuttX does not build for the ESP32-S3 with Wi-Fi |
| `nuttx-syscall-depend.patch` | If you change a header of NuttX, its wrappers for `CONFIG_SIG_SYSCALL_DEFER` are not compiled again |
| `apps-shell-ctrl-c.patch` ([4501](https://github.com/apache/nuttx-apps/pull/4501)) | With a pipe, Ctrl-C only ends the last program |
| `nuttx-crypto-des.patch` | The crypto of NuttX, which the SSH server needs, always has DES. This adds `CONFIG_CRYPTO_SW_DES`, to leave it out: its license wants an acknowledgement in the advertising of your product |
| `nuttx-task-heap.patch` ([24319](https://github.com/apache/nuttx/pull/24319)) | With `CONFIG_MM_TASK_HEAP`, NuttX can crash when `ocre` ends |
| `nuttx-wait-signal.patch`, `apps-shell-signal-status.patch` | The exit status of a command after Ctrl-C is 1 and not 130 |
| `nuttx-local-hangup.patch` ([24263](https://github.com/apache/nuttx/pull/24263)) | After Ctrl-C in `ocre run`, the container can continue to run, and to read the terminal |
| `nuttx-local-closed-files.patch` ([24484](https://github.com/apache/nuttx/pull/24484)) | `ocred` refuses a request with "Expected 3 file descriptors, but got 0" if the program closes its connection right after it, for example with [`cancel_fd`](../building/application/OcreLibrary.md#cancel-a-call-that-waits) |
| `nuttx-local-lost-files.patch` ([24760](https://github.com/apache/nuttx/pull/24760)) | If a program has no free file descriptor for a file that it receives over a local socket, `recvmsg()` does not say that the file is lost |
| `nuttx-pty-nonblock.patch` ([24483](https://github.com/apache/nuttx/pull/24483)) | A container with a [pseudo terminal](../using/vfs/drivers/bind.md) can wait for ever, although the driver opens it with `O_NONBLOCK`, also after the other side is closed |
| `nuttx-pty-poll.patch` | If you paste much text over SSH while the container writes, the SSH server can use all the CPU time. Then nothing else with a lower priority runs, such as the container |
| `nuttx-tty-canonical.patch` | [Ctrl-D](../using/modes/monolithic.md#ctrl-c-and-ctrl-d) does not end the input of a container with `ocre run`. With SSH, the container gets Backspace like all the other keys, and each key at once. After Ctrl-C, the next program can get what you typed before it |
| `nuttx-local-recv-end.patch` ([24337](https://github.com/apache/nuttx/pull/24337)) | The [remote control](../using/RemoteControl.md#nuttx-and-zephyr) uses all the CPU time after each command, until the client closes its connection |
| `nuttx-pipe-hangup.patch` ([24475](https://github.com/apache/nuttx/pull/24475)) | `poll()` only tells that a pipe was closed after somebody has read what is in it. If the client of the [remote control](../using/RemoteControl.md#nuttx-and-zephyr) is gone, the connection can stay open for up to two seconds after the container has ended |
| `nuttx-pipe-size.patch` ([24759](https://github.com/apache/nuttx/pull/24759)) | After a program has changed the size of a pipe with `F_SETPIPE_SZ`, its memory is never freed |
| `apps-redirection.patch` ([4489](https://github.com/apache/nuttx-apps/pull/4489)) | Some [redirections and pipes](../using/modes/monolithic.md#files-and-pipes) of the shell do not work |
| `apps-dropbear-restart.patch` ([4518](https://github.com/apache/nuttx-apps/pull/4518)) | If the SSH server is stopped and started again without a restart of the device, NuttX can crash at the next login |
| `nuttx-sim-udp-reuse.patch` | In the simulator, two programs can have the same port for UDP |
| `nuttx-sim-family.patch` ([24217](https://github.com/apache/nuttx/pull/24217)) | In the simulator, a container cannot be a server with the [virtual files](../using/vfs/drivers/tcp_server.md) for the network |
| `nuttx-sim-usrsock-readable.patch` ([24334](https://github.com/apache/nuttx/pull/24334)) | In the simulator, a server sometimes believes that a client waits although there is none |
| `nuttx-usrsock-cancel.patch` ([24264](https://github.com/apache/nuttx/pull/24264)) | In the simulator, NuttX stops if a program ends while it waits for the network |
| `nuttx-usrsock-connect.patch` ([24316](https://github.com/apache/nuttx/pull/24316)) | In the simulator, a container believes that it is connected while the server has not answered yet |

The patches with a number are already in the master branch of NuttX. If your NuttX is newer than the commit in the build script, leave out the ones that it already has. The exception is `nuttx-signal-termination.patch`: only a part of it is there, so you still need the rest.

When our version of NuttX has one of them, we remove the patch.
