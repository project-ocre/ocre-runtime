<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr Board: `native_sim`

**native_sim** is the simulator of Zephyr. The firmware is a program that runs on your Linux computer, so you can develop, test and debug without a board. There is nothing to flash, the console is your terminal, the debugging tools of Linux work with it, and the network needs no hardware. CI also runs its tests with it. More information can be found in the [Zephyr documentation](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html).

| Feature | In Ocre |
|---------|---------|
| 64-bit variant, `native_sim/native/64` | Supported by the `mini`, `demo` and `firmware` samples. CI uses this one |
| 32-bit variant, `native_sim` | Supported by the same samples. On a 64-bit computer, it needs [`gcc-multilib`](#build) |
| Memory | 10 MB for `malloc()` in both variants, with `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=10485760`. This is more than the default of Zephyr |
| Flash | Simulated, with 32 MB (`flash0`). 16 MB of it are the [storage partition](../../BuildSystemZephyr.md#storage-partition), for the images of the containers |
| Network | In the `firmware` sample, in [two ways](#network) |
| LEDs, buttons, sensors and other hardware | None |

## Build

Start with [Get Started with Zephyr](../../GetStartedZephyr.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/
```

This command does not preload any image. To add some, use `OCRE_SDK_PRELOADED_IMAGES`, as described in the [firmware sample](../../samples/firmware.md#building). The build writes them to `build/flash.bin`, which is the flash of the simulation.

For the 32-bit variant, use `native_sim` as the board. On a 64-bit computer, this needs `gcc-multilib`. A 32-bit computer does not need it. The [tools for Ubuntu](../../GetStartedZephyr.md#tools-for-ubuntu) already have it, but the Devcontainer does not. To install it:

```sh
sudo apt install gcc-multilib
```

## Run

After the build, with any of the two networks, start the simulation from the same directory:

```sh
west build -t run
```

## Console

There is no serial port: the console is the terminal where you started the simulation. You see something like this:

```text
*** Booting Zephyr OS build <version> ***

ocre:~$
```

Type the commands in the same terminal, for example to run a container, if you have preloaded its image:

```text
ocre:~$ ocre run hello-world.wasm
```

The commands are in [Ocre CLI](../../cli/commands.md), and [ocre in a firmware](../../cli/firmware.md) has what is different from Linux.

## Network

Only the `firmware` sample has a network. There are two ways, and you choose one when you build it:

| | TAP | NSOS (native sockets) |
|---|---|---|
| What it is | A virtual Ethernet interface on your computer. With it, the simulation can communicate with the real network | The simulation uses the sockets of your computer, and so its network, directly |
| Options | `CONFIG_ETH_NATIVE_TAP=y`. This is the default, so no other file is needed | `CONFIG_NET_SOCKETS` and `CONFIG_NET_SOCKETS_OFFLOAD`, in the file `boards/overlay-nsos.conf` of the sample |
| Build | With the command [above](#build) | With `-DEXTRA_CONF_FILE=boards/overlay-nsos.conf` |
| Your computer needs | The interface `zeth`. The [networking documentation of Zephyr](https://docs.zephyrproject.org/latest/connectivity/networking/index.html) explains how to create it | Nothing |

To build it with NSOS, from the root of the repository:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/ -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
```

When it runs, check the network in its console:

```text
ocre:~$ net iface
```

With TAP, the output is like this:

```text
Interface eth0 (0x4ba390) (Ethernet) [1]
===================================
Link addr : 02:00:5E:00:53:31
MTU       : 1500
Flags     : AUTO_START,IPv4,IPv6
Device    : zeth0 (0x4b8b50)
Status    : oper=UP, admin=UP, carrier=ON
```

And with NSOS:

```text
Interface net0 (0x4c1988) (<unknown type>) [1]
=========================================
MTU       : 1500
Flags     : AUTO_START,IPv4,IPv6
Device    : nsos_socket (0x4c0008)
Status    : oper=UP, admin=UP, carrier=ON
IPv4 unicast addresses (max 1):
    192.0.2.1/255.255.255.0 overridable preferred infinite
```

With NSOS, a web server on your computer has the address `127.0.0.1`. The [first example](../../vfs/README.md#the-first-example) of the virtual files downloads an image in this way.

## Memory

There is only one kind of memory, the one of your computer. Everything of the containers is in the 10 MB for `malloc()`, except the stacks: they are in the system heap of Zephyr, as on the real boards. In the `firmware` sample, it has 128 KB, with `CONFIG_HEAP_MEM_POOL_SIZE`.

## Test

CI uses `native_sim/native/64` for the [system tests on Zephyr](../../tests/SystemTests.md#zephyr), and for the [end-to-end tests](../../tests/SystemTests.md#on-native_sim-and-in-qemu) of the `firmware` sample. The second link explains how to run them on your computer.

## Limitations

- It only runs on Linux.
- The 32-bit variant needs `gcc-multilib` on a 64-bit computer. Install it before you build this variant.
- There is no hardware: no LED, no button and no sensors. A container can still use the simulated [pins](../../vfs/drivers/gpio.md#blink) of the port `gpio0`, if the firmware is built with `-DCONFIG_GPIO=y`.
