<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# End-to-end tests

These tests type commands in a terminal, as a user does, and check what appears there. They use the finished programs, or the firmware, and do not call any code of Ocre.

This page is for everybody who changes Ocre. It shows how to run these tests, and how to add one. The [test overview](README.md) explains which tests a change needs.

`tests/system/cli/test_cli.py` is the test of the `ocre` command. It has the same cases for every mode and system:

| Target | How to run it | Terminals | In CI |
|--------|---------------|-----------|-------|
| Daemon, on Linux | [`test_cli.py daemon`](#on-linux) | Two pseudo-terminals | Yes |
| Daemon, with all the commands over [TCP](../../using/RemoteControl.md) | `test_cli.py daemon-tcp` | Two pseudo-terminals | Yes |
| The same, with a key | `test_cli.py daemon-key` | Two pseudo-terminals | Yes |
| Daemonless, on Linux | [`test_cli.py daemonless`](#on-linux) | Two pseudo-terminals | Yes |
| Daemon in the [OCI image with Ocre](../../using/OciImage.md), with the `ocre` of the host | [`test_cli.py oci`](#with-the-oci-image) | Two pseudo-terminals | Yes |
| [Monolithic](../../using/modes/monolithic.md) on NuttX, in its simulator | [`test_cli.py nuttx sim`](#on-nuttx) | The console, and SSH | Yes |
| Monolithic on NuttX, on an emulated Arm Cortex-A7 in QEMU | [`test_cli.py nuttx qemu-armv7a`](#on-nuttx) | The console, and SSH | Yes |
| Monolithic on NuttX, on a real board | [`test_cli.py nuttx-board`](#on-a-real-board) | The serial port, and SSH if the board has a network | No |
| NuttX and Zephyr, with the `ocre` of the computer over [TCP](../../using/RemoteControl.md) | [`--remote OCRE`](#with-the-remote-control) | Two pseudo-terminals | The simulators and QEMU |
| Monolithic on Zephyr, on `native_sim` and in QEMU | [`test_cli.py firmware`](#on-zephyr) | The console, and SSH | Yes |
| Monolithic on Zephyr, on a real board | [`test_cli.py board`](#on-a-real-board) | The serial port, and SSH if the board has a network | No |

The packages for Linux and the OCI image have their own end-to-end tests. They install a package, or start the image, and use the services and commands: check the [package tests](PackageTests.md).

## How it works

It makes the images with [`ocre-image`](../../containers/BuildingImages.md#with-ocre-image), and pulls them from a registry in the test. This is the one of `ocre-image serve`, with faults that a test can switch on, such as a wrong digest, a missing permission, or a connection that ends too early. So the tests need no internet, except some of the ones [on a real board](#on-a-real-board). For https, the test creates its own certificates with the `openssl` program. They are new each time, and never in the repository. The containers are all the same small program, `tests/system/apps/cli.c`, which does what its arguments say.

Only a few tests use other programs from this directory: `network.c` and `sockets.c` for the network, `shared_heap.c` for the shared memory, and the one in `threads_wasm.h` for busy containers with threads on NuttX.

The differences between the targets are in `targets.py`. For example, on NuttX and Zephyr only 4096 bytes of the output of a container are kept, and on Zephyr the commands cannot use pipes or files as their input and output. If something else is different, a test fails.

The test ends after 30 minutes, or after two hours on a real board, and tells where it was. Set the `OCRE_CLI_TIMEOUT` environment variable, in seconds, to change this. With 0, there is no limit. `make run-systests` and CI use less, so that the test always ends before their own limits.

If the programs were built with a [sanitizer](README.md#sanitizers), the test fails if it finds an error in any process on Linux, also in the ones of the containers and of the daemon.

If the start of the test fails, it still stops what it has started, and removes its files.

## Several tests at the same time

Most of the tests wait for something, so several can run at the same time. This only takes about a third of the time:

```sh
python3 tests/system/cli/test_cli.py --jobs 4 daemonless build/src/programs/daemonless/ocre
```

There is one process for each part, with its own simulator, flash, ports and terminals. Each line of the output begins with the number of its part, and the names of the tests that failed are again at the end. At the end, it also compares what all the parts together have used with the documentation.

A part always has the same tests, in the same order. To repeat only one of them, use its number: `--part 2/4`.

- The environment variable `OCRE_CLI_JOBS` is the same as `--jobs`. CI uses it with 4, except for the simulated pins, and `make run-systests` also reads it.
- Each part of QEMU needs a processor, so do not use more parts than you have processors. On macOS, QEMU does not work with several parts, because each one needs its own address, such as 127.0.0.2.
- A real board and the OCI image do not have parts, because there is only one of them. It is the same for the [firmware for the users](#the-firmware-for-the-users) in a simulator with the remote control, because it always listens on the same port. The option is ignored there.
- It does not work together with the [simulated pins](#pins-on-linux) on Linux, because all the parts would use the same ones.

## On Linux

It is one of the system tests of the [daemon](SystemTests.md#daemon-and-client) and of [daemonless](SystemTests.md#daemonless), so `make run-systests` also runs it. Its name there is `test_cli`.

To only run some tests, give the path of the program, and the names of the classes or of the cases. Here, Ocre was built in the directory `build`, as in [Building for Linux](../../building/Linux.md):

```sh
python3 tests/system/cli/test_cli.py daemonless build/src/programs/daemonless/ocre Attach Logs.test_follow
```

For the daemon, the arguments are `daemon`, `daemon-tcp` or `daemon-key`, and the paths of `ocre` and of `ocred`. The last two have their own target of `make`, `run-remote-systests`.

### Pins on Linux

The cases for the driver [`gpio`](../../using/vfs/drivers/gpio.md) need a GPIO chip. They never use a real one, because something can be connected to it. The kernel can simulate one, with the module `gpio-sim`. This script creates it, and removes it at the end:

```sh
sudo tests/system/cli/gpio_sim.sh create
python3 tests/system/cli/test_cli.py daemonless build/src/programs/daemonless/ocre Devices
sudo tests/system/cli/gpio_sim.sh remove
```

In a container, such as a Devcontainer, run the script on the computer, and start the container with `--privileged -v /dev:/dev -v /sys/kernel/config:/sys/kernel/config`. If the chip is not there, these cases are skipped. CI has a job with it.

The case for the driver [`mmio`](../../using/vfs/drivers/mmio.md) needs registers that nobody uses. **Only run it in a virtual machine.** Set `OCRE_TEST_REGISTERS` to the address of a device there, and run it as root. For example, the machine `virt` of QEMU for Arm has a clock at `0x9010000`. The case never reads or writes the registers. CI does not run it, but the [unit tests](UnitTests.md) use the same code with usual files.

## With the OCI image

The daemon runs in the OCI image, and `ocre` on the computer, as described in [Use it from the host](../../using/OciImage.md#use-it-from-the-host). The test takes the command that starts it from that page. This is the only target that uses the C library of Alpine Linux, which is musl.

It needs Linux, and Docker or Podman. Set `CONTAINER_ENGINE` to choose one:

```sh
packages/oci/build.sh ocre:test
cmake -S . -B build/client
cmake --build build/client --target ocre_cli
tests/system/cli/test_cli.py oci build/client/src/programs/daemon/ocre ocre:test
```

## On NuttX

From the root of the repository, with the [tools for NuttX](../../building/Nuttx.md#tools):

```sh
tests/system/nuttx/build.sh sim cli build/sim-cli
tests/system/cli/test_cli.py nuttx sim build/sim-cli
```

The flash is the file `flash.bin` in the build directory, or in `parts/K` there if there are [several parts](#several-tests-at-the-same-time). Each run begins with a new one. The tests end the simulator or QEMU at any moment, and start it again with the same file, as if the device had lost its power.

For QEMU, the board is `qemu-armv7a`. The other tests use `mps2-an521`, but NuttX has no driver for its network.

## On Zephyr

From the directory of the west workspace:

```sh
ocre-runtime/tests/system/cli/build.sh mps2/an521/cpu0
ocre-runtime/tests/system/cli/test_cli.py firmware build
```

For `native_sim`, the board is `native_sim/native/64`. Here too, the flash is a file, and each run begins with a new one.

`build.sh` also creates certificate authorities in `build.certificates`, and adds them to the firmware. It also adds [the ones of a release](../../building/samples/firmware.md#the-firmware-of-a-release), which are in the Devcontainers and in the package `ca-certificates`, to test that Mbed TLS accepts them. The test finds them there, next to `build`, and uses their keys for the certificates of its servers.

## With the remote control

The simulators and QEMU can also be tested through the [remote control](../../using/RemoteControl.md). Then the commands are the ones of `ocre` on this computer, and go to the device over the network. This needs Linux. Build `ocre` first, in the root of the repository, as for the [OCI image](#with-the-oci-image). Then add `--remote` with its path. For NuttX, from the root of the repository:

```sh
tests/system/cli/test_cli.py nuttx sim build/sim-cli --remote build/client/src/programs/daemon/ocre
```

For Zephyr, from the directory of the west workspace:

```sh
ocre-runtime/tests/system/cli/build.sh native_sim/native/64
ocre-runtime/tests/system/cli/test_cli.py firmware build --remote ocre-runtime/build/client/src/programs/daemon/ocre
```

The test creates a new key each time, and writes it in the console. If the firmware was built with `CONFIG_OCRE_REMOTE_WITHOUT_KEY`, there is no key. For this, add the options to the command that builds it: `build/sim-cli -c FILE` for NuttX, and `-DCONFIG_OCRE_REMOTE_WITHOUT_KEY=y` for Zephyr.

A [real board](#on-a-real-board) can do it too, if it has a network. The firmware is the same as for the test in the console. Add `--remote` to the command with the addresses of the board and of your computer. It also needs `--connect`:

```sh
tests/system/cli/test_cli.py nuttx-board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build/certificates --connect network.txt --remote build/client/src/programs/daemon/ocre
```

The test only uses the serial port to restart the board, to connect it to the network, and to write the key. It removes the key at the end, so nobody can control the board after it. The tests that need more commands at the same time than the firmware allows are skipped. If your firmware has another value for `CONFIG_OCRE_REMOTE_MAX_CLIENTS` than 2, add it with `--clients`.

## On a real board

CI cannot do this, so do it if your change depends on the hardware. It works with any board that has the `firmware` sample. It only needs Python and the serial port.

**The test removes all the containers and volumes on the board**, also the ones that it did not create, and it can remove images. So do not use a board with something that you need.

1. Build the firmware. For NuttX, from the root of the repository. The test needs a few more commands in the firmware, which this script adds:

   ```sh
   tests/system/nuttx/build.sh pimoroni-pico-plus-2-w cli
   ```

   For Zephyr, from the directory of the west workspace:

   ```sh
   ocre-runtime/tests/system/cli/build.sh pico_plus2/rp2350b/m33_0/w
   ```

2. Flash it. How to do this is in the page of the board. The file is in the table below.

3. Close all the programs that use the serial port, and run the test. For NuttX:

   ```sh
   tests/system/cli/test_cli.py nuttx-board /dev/ttyACM0
   ```

   And for Zephyr:

   ```sh
   ocre-runtime/tests/system/cli/test_cli.py board /dev/ttyACM0
   ```

These are the files to flash. They have the firmware and the image for the containers:

| Board | With NuttX | With Zephyr |
|-------|------------|-------------|
| Pico Plus 2 W | [`build/firmware/nuttx.uf2`](../../building/boards/nuttx/pico_plus2_w.md#flash) | [`build/zephyr/merged.hex`](../../building/boards/zephyr/pico_plus2_w.md) |
| ESP32-S3-DevKitC-1 | [`build/firmware/nuttx.bin`](../../building/boards/nuttx/esp32s3_devkitc.md#flash) | [`build/zephyr/merged.bin`](../../building/boards/zephyr/esp32s3_devkitc.md) |
| B-U585I-IOT02A | Not supported | [`build/zephyr/merged.hex`](../../building/boards/zephyr/b_u585i_iot02a.md#flash) |

The tests that need a network or a second terminal are skipped. If the board has a network, give the addresses of the board and of your computer. If the network is Wi-Fi, connect it in the console of the board before you run the test. The page of the board has the commands for this. `ifconfig` shows the address with NuttX, and `net ipv4` with Zephyr.

Some tests restart the board, and then somebody has to connect it to the network again. So write the commands for this into a file, for example `network.txt`, and delete it after the test, because it has your password. With NuttX, it looks like this:

```
ifup wlan0
wapi psk wlan0 "PASSWORD" 3 2
wapi essid wlan0 "NETWORK" 1
sleep 3
renew wlan0
```

And with Zephyr:

```
wifi connect -s "NETWORK" -k 1 -p "PASSWORD"
```

Then run the test. With NuttX, the second terminal is SSH: the test adds the user `test` with a random password, starts the SSH server, and removes the user at the end:

```sh
tests/system/cli/test_cli.py nuttx-board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build/certificates --connect network.txt
```

With Zephyr, the second terminal is SSH too: the test creates a key with the name `test`, if the board does not have it yet, and starts the server with a random password:

```sh
ocre-runtime/tests/system/cli/build.sh pico_plus2/rp2350b/m33_0/w
ocre-runtime/tests/system/cli/test_cli.py board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build.certificates --connect network.txt
```

Without `--connect`, the tests that restart the board are skipped. It is not necessary for a board without a network. Without `--certificates`, the tests of https are skipped. With it, some of them need the internet: the board downloads from `dns.google`, `gitlab.com`, GitHub and `ghcr.io`. The firmware needs `CONFIG_OCRE_DOWNLOAD_HTTPS` for them, with [NuttX](../../building/application/NuttxConfiguration.md#downloads-with-https) and with [Zephyr](../../building/application/ZephyrConfiguration.md#downloads-with-https).

With the first versions of the RP2350, such as on many Pico Plus 2 W, add `--rp2350-e9`. A pin with `pull=down` can stay high there. This is the error E9 in the datasheet of the chip, and the test does not use this option then.

With the remote control, the test takes 45 to 50 minutes on the ESP32-S3, and 75 minutes on the Pico Plus 2 W. Writing to the flash and the encryption of each connection need a large part of it.

## The firmware for the users

The firmware for these tests has a few more options than the one that we publish: more commands, less messages in the console, and the certificate authorities of the test. This can hide an error. So CI also runs the test with the firmware exactly as the users get it, for the simulators and QEMU of NuttX and for the simulator of Zephyr. It is the one that CI offers as a [download](../GithubWorkflows.md#results).

For this, build the `firmware` sample as its [page](../../building/samples/firmware.md) describes, and add `--published`. For NuttX, from the root of the repository:

```sh
src/samples/firmware/nuttx/build.sh sim
tests/system/cli/test_cli.py nuttx --published sim build
```

And for Zephyr, from the directory of the west workspace:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- -DEXTRA_CONF_FILE=boards/overlay-nsos.conf
ocre-runtime/tests/system/cli/test_cli.py firmware --published build
```

CI also checks that the firmware for each board, also for the real ones, has the features of Ocre, so that nobody switches one off without noticing it. The script reads the configuration of the build. It has a list of the options that have to be off, with the reasons:

```sh
tests/kconfig/published.py nuttx build/firmware/.config
```

On a real board, do the test with the firmware of a release, or with the one from CI. The board needs a network, because there is no image in this firmware:

```sh
tests/system/cli/test_cli.py nuttx-board /dev/ttyACM0 --published --address 192.168.1.10 --server 192.168.1.2 --connect network.txt
```

Such a firmware only trusts public certificate authorities. So here, the test of https downloads a file from GitHub, and needs a connection to the internet, also in the simulators and in QEMU. **Only a real board shows if its memory is enough for this,** because the simulators have more.

The cases that need the other options are skipped. The simulators have no registers, so there, the test only checks that the driver [`mmio`](../../using/vfs/drivers/mmio.md) is in the firmware and does not allow any address.

## Skipped tests

Not every target has everything, so each one skips some tests. `tests/system/cli/skips.py` has all the reasons, in one list. If a target does not have something, and the list does not say it, the test fails at the start. It also fails if the list has a reason that is not right anymore.

Some reasons depend on your computer or your board, for example if there is no WASI SDK. They are in the second list of this file. The third one is only for `--published`.

## Add a case

Add a function to one of the classes in `test_cli.py`. `self.ok()` runs a command that has to succeed, and `self.fails()` one that has to fail. After `first.run()`, `first.status` is the exit status of the command. After each case, the containers and volumes are removed.

If only some targets have a feature, add an attribute to `targets.py`, `@needs("...")` before the function, and the reason to `skips.py`. Use `needs()` for all of this, and not `skipTest()`.

The test uses everything that the page of [the `ocre` command](../../using/cli/ocre.md) documents for the target. When all the cases have passed, it reads this page, and compares it with the commands that the cases have typed. It fails in these cases:

- A command, a shortcut or an option is documented, but was never used with success. So if you add an option, document it and add a case. The same is true for the [drivers](../../using/vfs/README.md#the-drivers) of the virtual files, with the options in the table of each page in `docs/using/vfs/drivers`.
- One was used, but is not documented.

For example, if there is no case for `-r`:

```text
The documentation has this, but no test used it with success. Add a case to test_cli.py. If this target does not have it, say it in the page, or use an attribute in targets.py, and NOT_EVERYWHERE:
  ocre container create -r RUNTIME
```

The pages are read by `documented.py`. It finds the headings with the name of a command, the lines with `Usage:`, the lists of options, and the shortcuts. So write new ones in the same way as the others there. If only some modes or systems have a command or an option, [a comment in the page](../RenderDocs.md#text-for-some-readers) says it. If only one build does not have it, one attribute of its target must say it: `NOT_EVERYWHERE` in `test_cli.py` has the list.

This does not check the values of the options, or what the text says. And there is no comparison if you only run some of the cases.
