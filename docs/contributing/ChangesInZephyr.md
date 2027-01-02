<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Changes in Zephyr

This page is for anyone who builds Ocre with Zephyr. It lists the corrections that are not in the release of Zephyr that we use, and what happens without them. The [west project](../building/Zephyr.md#the-west-project) of Ocre already has all of them. The same page for the other system is the one for [NuttX](ChangesInNuttx.md).

`west.yml` does not use the release 4.5.1 of Zephyr directly, but the branch [`ocre-v4.5.1`](https://github.com/project-ocre/zephyr/tree/ocre-v4.5.1) of our copy. It is this release with some corrections, most of them for the network, and two pull requests for the [Pico Plus 2 W](../building/boards/zephyr/pico_plus2_w.md):

| Pull request | For | State |
|--------------|-----|-------|
| [130558](https://github.com/zephyrproject-rtos/zephyr/pull/130558) | The external RAM | In Zephyr after 4.5.1 |
| [130575](https://github.com/zephyrproject-rtos/zephyr/pull/130575) | The board | Not in Zephyr yet |
| [127967](https://github.com/zephyrproject-rtos/zephyr/pull/127967) | IPv6. Without it, the packets for a host that does not answer take all the buffers for sending | In Zephyr after 4.5.1 |
| [122827](https://github.com/zephyrproject-rtos/zephyr/pull/122827) | Connections to some servers, such as the ones of GitHub. Without it, the board uses `127.0.0.1` as its own address for them, so nothing reaches the server, and `ocre pull` ends with "Connection refused" | In Zephyr after 4.5.1 |
| [124684](https://github.com/zephyrproject-rtos/zephyr/pull/124684) | The crypto library, when several threads use it at the same time. Without it, for example a login with SSH during a download with https can fail. This adds the option `CONFIG_MBEDTLS_THREADING_C` | Not in Zephyr yet |
| Not proposed yet | The end of a TCP connection, if the other side has not acknowledged all the data. Without it, a container can wait for the end until the connection times out, and then gets an error | Not in Zephyr yet |
| Not proposed yet | `poll()` and the end of a connection. Without it, a program can wait forever if the connection ends just before `poll()` begins to wait | Not in Zephyr yet |
| Not proposed yet | Several threads that wait for the same socket. Without it, only one of them notices the end of the connection, and the others wait forever | Not in Zephyr yet |
| Not proposed yet | UDP sockets that a program does not read. Without it, the packets for them take all the network buffers, and then nothing else can use the network. This adds the option `CONFIG_NET_SOCKETS_DGRAM_RX_SHARE` | Not in Zephyr yet |
| Not proposed yet, but reported in [130828](https://github.com/zephyrproject-rtos/zephyr/issues/130828) | The network of QEMU with `mps2/an521`. Without it, the largest packets never arrive, and for example a login with SSH hangs. This happens with many receive buffers, such as the 64 of our firmware | Not in Zephyr yet |
| Not proposed yet | The network of QEMU with `mps2/an521`, after there was no buffer for a packet. Without it, nothing arrives anymore, for example during a download with https | Not in Zephyr yet |
| Not proposed yet | The time of `pthread_cond_timedwait()` and similar functions. Without it, they can end up to 1 ms too early. In `native_sim`, a container that uses a timer can then stop the whole program | Not in Zephyr yet |
| Not proposed yet | Sending without waiting. Without it, a send with `O_NONBLOCK` waits up to one second if there is no free network buffer | Not in Zephyr yet |
| Not proposed yet | Busy threads on Cortex-M. Without it, a busy thread can keep the others with the same priority from running, for example the other threads of its container. This happens if the clock interrupts a thread that begins to wait | Not in Zephyr yet |

If you use Ocre in [your own workspace](../building/application/CustomZephyrApplication.md), you need the corrections if your containers use the network or more than one thread, or if the device uses SSH, https, signatures or the remote control, and the pull requests for the Pico Plus 2 W. Without them, Zephyr says that it does not find the board. Use the same branch, or a version of Zephyr that has all of them.

When there is a release with all of them, `west.yml` goes back to it.
