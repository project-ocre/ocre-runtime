<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Simulator (native_sim) with Zephyr

You do not need a board to try Ocre on Zephyr. The simulator of Zephyr is `native_sim`, a program for Linux that has Zephyr inside. It is the quickest way to build and to debug. [QEMU](qemu.md) is slower, but runs the code for a real processor.

| | |
|---|---|
| Name in Zephyr | `native_sim/native/64`, or `native_sim` with [32 bits](#32-bit-variant) |
| What it is | A program for Linux. The [Zephyr documentation](https://docs.zephyrproject.org/latest/boards/native/native_sim/doc/index.html) has more about it |
| Samples | [`firmware`](../../samples/firmware.md), [`mini`](../../samples/mini.md) and [`demo`](../../samples/demo.md) |
| Memory | 10 MB for `malloc()`, with `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=10485760`. This is more than the default of Zephyr |
| Images, volumes and containers | A flash of 32 MB (`flash0`), in the file `flash.bin`. 16 MB of it are the [storage partition](../../Zephyr.md#storage-partition), with littlefs |
| Network | The one of your computer, in [two ways](#network) |

The same for NuttX is [`sim`](../nuttx/simulator.md).

## Build

Follow [Building for Zephyr](../../Zephyr.md) to have a working build environment. Then build the [firmware](../../samples/firmware.md) sample, from the root of the repository, with an image to try it:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/ -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf -DOCRE_SDK_PRELOADED_IMAGES=hello-world
```

The file `overlay-nsos.conf` is for the [network](#network).

[Images for Zephyr](../../samples/firmware.md#images-for-zephyr) has more about the images. The build writes them to `build/flash.bin`, which is the flash of the simulation.

### 32-bit variant

Use `native_sim` as the board. On a 64-bit x86 computer, this needs `gcc-multilib`, which is not in the Devcontainer and not in the list of the [tools for Ubuntu](../../Zephyr.md#tools-for-ubuntu). To install it:

```sh
sudo apt install gcc-multilib
```

## Start

After the build, start the simulator from the same directory:

```sh
west build -t run
```

There is no serial port: the console is the terminal where you started it. This is the shell of Zephyr:

```text
*** Booting Zephyr OS build <version> ***

ocre:~$ ocre run hello-world
```

The commands are in the page of [`ocre`](../../../using/cli/ocre.md), and [Monolithic](../../../using/modes/monolithic.md#on-zephyr) has what is different from Linux.

To end the simulator, type Ctrl-C.

## Keep the flash

The simulator uses the file `build/flash.bin` again the next time. So the images, the volumes and the [containers](../../samples/firmware.md#after-a-restart-of-the-device) are still there, as on a real board. To begin again, build the firmware again with `-p always`, which removes the build directory.

## LED and button

There is no real LED or button, but there is a port `gpio0` with simulated [pins](../../../using/vfs/drivers/gpio.md). Its pin 0 has the name `led0`, as on a board, so a container can [blink](../../../using/vfs/drivers/gpio.md#blink) a LED that nobody can see. There is no name for a button, and nothing changes the level of an input.

## Network

Only the `firmware` sample has a network. There are two ways, and you choose one when you build it. Without one of them, there is only the interface `lo`: a container can use the server of another one, but nothing outside of the simulator.

| | NSOS (native sockets) | TAP |
|---|---|---|
| What it is | The simulation uses the sockets of your computer, and so its network, directly. This is the easiest way | A virtual Ethernet interface on your computer. With it, the simulation has its own network interface, as a board |
| Options | `CONFIG_NET_NATIVE_OFFLOADED_SOCKETS`, in the file `boards/overlay-nsos.conf` of the sample | `CONFIG_ETH_DRIVER`, which also enables `CONFIG_ETH_NATIVE_TAP` |
| Build | With `-DEXTRA_CONF_FILE=boards/overlay-nsos.conf`, as [above](#build) | With `-DCONFIG_ETH_DRIVER=y` instead |
| Your computer needs | Nothing | The interface `zeth`. The [networking documentation of Zephyr](https://docs.zephyrproject.org/latest/connectivity/networking/index.html) explains how to create it |

To build it with TAP, from the root of the repository:

```sh
west build -p always -b native_sim/native/64 src/samples/firmware/zephyr/ -- -DCONFIG_ETH_DRIVER=y
```

When it runs, check the network in its console:

```text
ocre:~$ net iface
```

With NSOS, there is the interface `lo`, and one with the address of your computer:

```text
Interface net0 (0x55e9e8) (<unknown type>) [2]
=========================================
MTU       : 1500
Flags     : AUTO_START,IPv4
Device    : nsos_socket (0x55c490)
Status    : oper=UP, admin=UP, carrier=ON
IPv4 unicast addresses (max 4):
    192.168.1.20/255.255.255.0 manual preferred infinite
```

And with TAP:

```text
Interface eth0 (0x56ede8) (Ethernet) [1]
===================================
Link addr : 02:00:5E:00:53:3B
MTU       : 1500
Flags     : AUTO_START,IPv4,IPv6
Device    : zeth0 (0x56c998)
Status    : oper=UP, admin=UP, carrier=ON
```

With TAP, it has no IPv4 address yet. Give it one in the network of `zeth`. For example, if `zeth` has the address `192.0.2.2` on your computer:

```text
ocre:~$ net ipv4 add 1 192.0.2.1 255.255.255.0
ocre:~$ net ipv4 gateway 1 192.0.2.2
```

With NSOS, a web server on your computer has the address `127.0.0.1`.

With NSOS, it can also use the servers in the internet, with their names. With TAP, this needs a network that leads there, and a DNS server: if `zeth` is in a network with DHCP, `net dhcpv4 client start 1` gets both, and the address. With https, it trusts the [authorities of a release](../../samples/firmware.md#the-firmware-of-a-release), so images can come from `ghcr.io`, for example. To trust others, [choose them](../../samples/firmware.md#https-with-zephyr) when you build it. **https is not secure here,** as the simulator says when it starts: check the [limitations](#limitations).

```text
ocre:~$ ocre run ghcr.io/project-ocre/samples/hello-world:0.9
```

With NSOS, this loads an [image](../../../containers/BuildingImages.md#convert-a-compiled-wasm-file) that you have built, from a web server on your computer:

```text
ocre:~$ ocre load http://127.0.0.1:8000/hello.tar
```

A registry on your computer also works, such as [`ocre-image serve`](../../../containers/BuildingImages.md#a-registry-for-tests).

For a second terminal, use the [SSH server](../../../using/RemoteShell.md#zephyr). With NSOS, its port is a port of your computer, so it is 2222 and not 22. There is no IPv6 with NSOS, because the server would use this port twice.

The `mini` and `demo` samples do not use the network, but Zephyr looks for the interface `zeth` when they start. If your computer does not have it, they print `Cannot create zeth`, and run anyway. This is the same for your own application, if it does not choose NSOS.

## Memory

There is only one kind of memory, the one of your computer. Everything of the containers is in the 10 MB for `malloc()`, except the stacks: they are in the system heap of Zephyr, as on the real boards. In the `firmware` sample, it has 128 KB, with `CONFIG_HEAP_MEM_POOL_SIZE`.

## Test

CI uses `native_sim` for the [system tests on Zephyr](../../../contributing/tests/SystemTests.md#zephyr), and for the [end-to-end tests](../../../contributing/tests/EndToEndTests.md#on-zephyr) of the `firmware` sample. The second link explains how to run them on your computer.

## Limitations

- The simulator only runs on Linux.
- There is no hardware: no sensors, and no LED and button except for the simulated pins.
- There is no source of random numbers, so others can predict them. With https and the [remote control](../../../using/RemoteControl.md), somebody in the network could then read and change everything, and others can also predict the key of the SSH server. So only use these for tests. The driver [`random`](../../../using/vfs/drivers/random.md) only works with `nowait`.
