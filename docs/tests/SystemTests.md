<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# System tests

This page is for everybody who changes Ocre. It shows how to build and run the system tests, and how to add one. To choose which tests to run for a change, check [Tests](README.md).

The system tests test Ocre as a whole, with the runtime engine and real containers.
By default, they build Ocre without instrumentation.

They run on Linux, Zephyr and NuttX.

The same tests are also used for the memory [leak checks](LeakChecks.md) and for the [coverage reports](CoverageReports.md).
There, Ocre is built with instrumentation, so it is not the same build.

This page has two of the [three levels](README.md#three-levels): the system tests of the library, for [Linux](#linux), [Zephyr](#zephyr) and [NuttX](#nuttx), which call its API, and the [end-to-end tests](#end-to-end-tests), which use the finished programs. The first level is the [unit tests](UnitTests.md), for one component without the others.

CI runs these tests for each pull request, and all of them must pass.

## Linux

### Build and run

Create a build directory and navigate to it:

```sh
mkdir tests/system/posix/build
cd tests/system/posix/build
```

Configure and build the cmake project. Note that `..` points to `tests/system/posix`:

```sh
cmake ..
make
```

To run all the tests, execute:

```sh
make run-systests
```

The last lines of the output are the summary of all the test programs, with the number of tests in the place of `N`:

```text
--------------------------
OVERALL UNITY TEST SUMMARY
--------------------------
N TOTAL TESTS 0 TOTAL FAILURES 0 IGNORED
```

If a test fails, its output is printed and the command fails. For each test program, there are also these files in the build directory:

- `test_*.log`: results of the tests, and the output of the containers
- `test_*.err`: messages from Ocre
- `test_*.testpass` or `test_*.testfail`: copy of the results, depending on the result. These are used for the summary.

A test program that does not finish in 300 seconds fails. Set the `OCRE_TEST_TIMEOUT` environment variable to change this.

The test programs share the same Ocre working directory, so `make` never runs two of them at the same time.

You can also run one test program `test_*` alone. Run it from the `ocre` subdirectory of the build directory, because it looks for the images in `./src/ocre/var/lib/ocre/images/`:

```sh
cd ocre
../test_lib
```

### Details

These are the test programs. Each one is built from the file with the same name in `tests/system`, such as `lib.c`:

| Program | What it tests |
|---------|---------------|
| `test_lib` | The functions that initialize the library |
| `test_ocre` | The contexts: how they are created and destroyed |
| `test_context` | One context: it creates the containers, and manages their lifetime |
| `test_container` | The functions of one container |
| `test_input_output` | The redirection of the standard streams of the containers |
| `test_vfs` | The [virtual files](../vfs/README.md), also with a container that tries to get out of what it was given, and with [random calls](#random-calls) |

`make run-systests` also runs `test_docs`, which is not a program: it is `tests/system/docs/examples.py`, with the [examples of the documentation](#examples-of-the-documentation). Its results are in `test_docs.log`, as for the others.

Check the source code of the tests for more details.

### Random calls

In `test_vfs`, a container calls the functions for files with random arguments. After each run, the test checks that the host still works, and that nothing outside of the container has changed. The numbers come from a seed, which is in the output, so the same run can be repeated. To look for errors for longer, use other seeds, and also a [sanitizer](README.md#sanitizers):

```sh
OCRE_TEST_RANDOM_SEED=1000 OCRE_TEST_RANDOM_RUNS=500 ../test_vfs
```

With threads, a run is not exactly the same each time.

### Daemon and client

The tests for the [daemon](../programs/daemon.md) are in `tests/system/posix-ipc`. They are built and run in the same way, just replace the directory in the instructions above.

`test_context`, `test_container` and `test_input_output` are the same as above, but use the client library instead of the Ocre Library. There is also `test_ocred`, which tests the behavior of the daemon and of the command line. A new daemon is started for each test case, and it has to exit cleanly in the end.

To also check for memory errors, leaks and undefined behavior in the daemon and in the client, configure it with:

```sh
cmake -DSANITIZER=ON ..
```

### Daemonless

The tests for the [daemonless](../programs/daemonless.md) program are in `tests/system/posix-daemonless`. As for the daemon, `test_context`, `test_container` and `test_input_output` are the same as for the Ocre Library, and `test_daemonless` tests what is specific to this program: the containers that outlive the command, their processes and control sockets, and the behavior when more than one process uses the same working directory. The `SANITIZER` option is also available.

## End-to-end tests

These tests use the finished programs, or the firmware, in the same way as a user: they type commands in a terminal, and check what appears there. They do not call any code of Ocre.

`tests/system/cli/test_cli.py` does this with the `ocre` command line. It is the same test for all the programs that have it:

| Target | Terminals |
|--------|-----------|
| Daemon and daemonless, on Linux | Two pseudo-terminals |
| Daemon in the [OCI image](../OciImage.md), with the `ocre` of the host | Two pseudo-terminals |
| `firmware` sample, on `native_sim` and in QEMU | The console, and telnet |
| `firmware` sample, on a [real board](#on-a-real-board) | The serial port, and telnet if the board has a network |
| [`ocred` on NuttX](../programs/nuttx.md), in its simulator | The console, and SSH |
| `ocred` on NuttX, on an emulated Arm Cortex-A7 in QEMU | The console, and SSH |
| `ocred` on NuttX, on a [real board](#on-a-real-board) | The serial port with the console, and SSH if the board has a network |

It downloads the images with `ocre pull`, from a web server in the test. For https, the test creates its own certificates with the `openssl` program. They are new each time, and never in the repository. The containers are all the same small program, `tests/system/apps/cli.c`, which does what its arguments say.

Only the tests for the network and for the shared memory use other programs from this directory: `network.c`, `sockets.c` and `shared_heap.c`.

The differences between the targets are in `targets.py`. For example, the shell of Zephyr has no pipes. If something else is different, a test fails.

The test ends after 30 minutes, or after an hour on a real board, and tells where it was. Set the `OCRE_CLI_TIMEOUT` environment variable, in seconds, to change this.

The packages for Linux and the OCI image have their own end-to-end tests. They install a package, or start the image, and use the services and commands: check the [package tests](PackageTests.md).

### On Linux

It is one of the system tests of the [daemon](#daemon-and-client) and of [daemonless](#daemonless), so `make run-systests` also runs it. Its name there is `test_cli`.

To only run some tests, give the path of the program, and the names of the classes or of the cases. Here, Ocre was built in the directory `build`, as in [Get Started with Linux](../GetStartedLinux.md):

```sh
python3 tests/system/cli/test_cli.py daemonless build/src/programs/daemonless/ocre Attach Logs.test_follow
```

For the daemon, the arguments are `daemon`, and the paths of `ocre` and of `ocred`.

### With the OCI image

The daemon runs in the OCI image, and `ocre` on the computer, as described in [Use it from the host](../OciImage.md#use-it-from-the-host). The test takes the command that starts it from that page. This is the only target that uses the C library of Alpine Linux, which is musl.

It needs Linux, and Docker or Podman. Set `CONTAINER_ENGINE` to choose one:

```sh
packages/oci/build.sh ocre:test
cmake -S . -B build/client
cmake --build build/client --target ocre_cli
tests/system/cli/test_cli.py oci build/client/src/programs/daemon/ocre ocre:test
```

### On native_sim and in QEMU

From the directory of the west workspace:

```sh
ocre-runtime/tests/system/cli/build.sh mps2/an521/cpu0
ocre-runtime/tests/system/cli/test_cli.py firmware build
```

For `native_sim`, the board is `native_sim/native/64`.

`build.sh` also creates certificate authorities in `build.certificates`, and adds them to the firmware. It also adds [the ones of a release](../samples/firmware.md#the-firmware-of-a-release), which are in the Devcontainers and in the package `ca-certificates`, to test that Mbed TLS accepts them. The test finds them there, next to `build`, and uses their keys for the certificates of its servers.

### On NuttX

From the root of the repository, with the [tools for NuttX](#nuttx):

```sh
tests/system/nuttx/build.sh sim cli build/sim-cli
tests/system/cli/test_cli.py nuttx sim build/sim-cli
```

The flash is the file `flash.bin` in the build directory. Each run begins with a new one. The tests end the simulator or QEMU at any moment, and start it again with the same file, as if the device had lost its power.

For QEMU, the board is `qemu-armv7a`. The other tests use `mps2-an521`, but NuttX has no driver for its network.

### On a real board

CI cannot do this, so do it if your change depends on the hardware. It works with any board that has the `firmware` sample. It only needs Python and the serial port, and takes about a minute after the board is flashed.

1. Build the firmware, from the directory of the west workspace:

   ```sh
   ocre-runtime/tests/system/cli/build.sh pico_plus2/rp2350b/m33_0/w
   ```

2. Flash `build/zephyr/merged.hex`, which has the firmware and the image for the containers. How to do this is in the page of the board, for example the [Pico Plus 2 W](../boards/zephyr/pico_plus2.md) or the [ESP32-S3](../boards/zephyr/esp32s3_devkitc.md), where the file is `merged.bin`.

3. Close all the programs that use the serial port, and run the test:

   ```sh
   ocre-runtime/tests/system/cli/test_cli.py board /dev/ttyACM0
   ```

The tests that need a network or a second terminal are skipped. If the board has a network, build the firmware with telnet, and give the addresses of the board and of your computer:

```sh
ocre-runtime/tests/system/cli/build.sh b_u585i_iot02a -DSHIELD=wiznet_w5500 -DCONFIG_SHELL_BACKEND_TELNET=y -DCONFIG_SHELL_TELNET_SUPPORT_COMMAND=y
ocre-runtime/tests/system/cli/test_cli.py board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build.certificates
```

Without `--certificates`, the tests of https are skipped. The firmware needs [`CONFIG_OCRE_DOWNLOAD_HTTPS`](../ZephyrConfiguration.md#downloads-with-https) for them.

If the board has [Wi-Fi](../boards/zephyr/pico_plus2.md#wi-fi), connect it in its console before you run the test. `net ipv4` shows its address.

Some tests restart the board. After this, somebody has to connect it to the network again. So write the commands for this into a file, give it to the test, and delete it after the test, because it has your password:

```sh
echo 'wifi connect -s "NETWORK" -k 1 -p "PASSWORD"' > network.txt
ocre-runtime/tests/system/cli/test_cli.py board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build.certificates --connect network.txt
```

Without `--connect`, the tests that restart the board are skipped. Without the addresses, `--connect` is not necessary.

With NuttX, the board can be the [Pico Plus 2 W](../boards/nuttx/pico_plus2_w.md) or the [ESP32-S3-DevKitC-1](../boards/nuttx/esp32s3_devkitc.md). The test needs a few more commands in the firmware, so build it with:

```sh
tests/system/nuttx/build.sh pimoroni-pico-plus-2-w cli
```

Flash `build/firmware/nuttx.uf2`, or `nuttx.bin` for the ESP32-S3, as the page of the board describes. The file with the commands that connect it to the network has more lines:

```
ifup wlan0
wapi psk wlan0 "PASSWORD" 3 2
wapi essid wlan0 "NETWORK" 1
sleep 3
renew wlan0
```

Connect it once by hand, to see its address with `ifconfig`, and run the test:

```sh
tests/system/cli/test_cli.py nuttx-board /dev/ttyACM0 --address 192.168.1.10 --server 192.168.1.2 --certificates build/certificates --connect network.txt
```

It takes 20 to 30 minutes, because writing to the flash is slow. The second terminal is SSH: the test adds the user `test` with a random password, starts the SSH server, and removes the user at the end. `--connect` and the addresses are as for Zephyr.

### Skipped tests

Not every target has everything, so each one skips some tests. `tests/system/cli/skips.py` has all the reasons, in one list. If a target does not have something, and the list does not say it, the test fails at the start. It also fails if the list has a reason that is not right anymore.

Some reasons depend on your computer or your board, for example if there is no WASI SDK. They are in the second list of this file.

### Add a case

Add a function to one of the classes in `test_cli.py`. `self.ok()` runs a command that has to succeed, and `self.fails()` one that has to fail. After `first.run()`, `first.status` is the exit status of the command. After each case, the containers and volumes are removed.

If only some targets have a feature, add an attribute to `targets.py`, `@needs("...")` before the function, and the reason to `skips.py`. Use `needs()` for all of this, and not `skipTest()`.

The test uses everything that the pages of the command line document. These are [the commands](../cli/commands.md), and the options of each program: [`ocre` with the daemon](../cli/daemon.md), [`ocre` without a daemon](../cli/daemonless.md) and [`ocre` in the firmware](../cli/firmware.md). When all the cases have passed, it reads these pages, and compares them with the commands that the cases have typed. It fails in these cases:

- A command, a shortcut or an option is documented, but was never used with success. So if you add an option, document it and add a case. The same is true for the [drivers](../vfs/README.md#the-drivers) of the virtual files, with the options in the table of each page in `docs/vfs/drivers`.
- One was used, but is not documented.

For example, if there is no case for `-r`:

```text
The documentation has this, but no test used it with success. Add a case to test_cli.py. If this target does not have it, use an attribute in targets.py, and NOT_EVERYWHERE:
  ocre container create -r RUNTIME
```

The pages are read by `documented.py`. It finds the headings with the name of a command, the lines with `Usage:`, the lists of options, and the shortcuts. So write new ones in the same way as the others there. If a target does not have something that is documented, one of its attributes must say it: `NOT_EVERYWHERE` in `test_cli.py` has the list.

This does not check the values of the options, or what the text says. And there is no comparison if you only run some of the cases.

## Zephyr

### Build and run

This needs the tools and the west workspace of [Get Started with Zephyr](../GetStartedZephyr.md). Run the commands of this section from the root of the repository, which is the directory `ocre-runtime` of the workspace.

To build the Zephyr system tests for the `native_sim/native/64` board:

```sh
west build -p always -b native_sim/native/64 tests/system/zephyr/context
```

Replace `context` with `container`, `input_output`, `lib`, `ocre`, `shell` or `vfs` to build different tests:

- `tests/system/zephyr/lib` - Tests the general library initialization functions
- `tests/system/zephyr/ocre` - Tests the Ocre library and management of contexts
- `tests/system/zephyr/context` - Tests context functionality, creating and managing the lifetime of containers
- `tests/system/zephyr/container` - Tests the specific functionality of a container
- `tests/system/zephyr/input_output` - Tests the redirection of the standard streams of the containers
- `tests/system/zephyr/shell` - Tests the `ocre` command of the firmware, with several shells at the same time
- `tests/system/zephyr/vfs` - Tests the [virtual files](../vfs/README.md)

To run the test:

```sh
west build -t run
```

The last lines of the output are the result, with the number of tests in the place of `N`:

```text
-----------------------
N Tests 0 Failures 0 Ignored
OK
```

### QEMU and real boards

The same tests also run on an emulated Arm Cortex-M33 in QEMU:

```sh
west build -p always -b mps2/an521/cpu0 tests/system/zephyr/context
west build -t run
```

The flash is simulated in RAM, and it is lost when QEMU exits. To exit from QEMU, press `Ctrl-a` and then `x`.

Zephyr does not exit when the tests finish. To stop automatically, in QEMU or in `native_sim`, use this instead of
`west build -t run`. It fails if a test fails, or if the tests do not finish in 360 seconds:

```sh
tests/system/zephyr/run.py
```

To build and run several of them, one after the other, as CI does:

```sh
tests/system/zephyr/run_suites.sh native_sim/native/64 lib ocre context
```

This also fails if the tests that ran are not the ones of the suite, or if there was no test.

They can also be built for the `b_u585i_iot02a` and `esp32s3_devkitc/esp32s3/procpu` boards. As with the demo sample, flash
`build/zephyr/merged.hex` or `merged.bin`, which has the program and the images, and read the result on the serial port.

### Details

Each test is a separate program. Run the build command for one test at a time, then execute `west build -t run` to run that specific test.

## NuttX

### Build and run

Use the `nuttx` [Devcontainer](../Devcontainers.md), or a Linux host with the packages of its Dockerfile. Build one test for the simulator, and run it:

```sh
tests/system/nuttx/build.sh sim context
tests/system/nuttx/run.sh sim
```

The first time, `build.sh` downloads NuttX to the `build` directory. After that, only what changed is built again. Use a different directory for each board, as the last argument of both scripts. Otherwise, everything is built again when the board changes.

To build and run all of them, and also the [end-to-end tests](#end-to-end-tests):

```sh
tests/system/nuttx/run_suites.sh sim
```

These are the tests:

- `lib`, `ocre`, `context`, `container` and `input_output`: the same as on the other platforms
- `client_context` and `client_container`: two of them again, with the [client library](../programs/nuttx.md#client-library) and `ocred`
- `vfs`: the virtual files and the POSIX timers of the Ocre SDK, only for the simulator, and only when it is named: `tests/system/nuttx/run_suites.sh sim vfs`. It is not in the list of CI, because two of its tests do not pass on NuttX yet: `test_end_waiting_to_connect` and `test_end_waiting_to_send`. `build.sh` also builds the programs of its containers, with the WASI SDK
- `programs`: programs that use Ocre one after the other
- `download`: the download of images, from a server in the same device

And these are the boards:

- `sim`: the simulator, which is a program for Linux
- `mps2-an521`: an emulated Arm Cortex-M33 in QEMU, the same one that is used for Zephyr
- `qemu-armv7a`: an emulated Arm Cortex-A7 in QEMU, only for the [end-to-end tests](#end-to-end-tests)

NuttX does not exit when the tests finish. So, `run.sh` stops it when they print the result. It fails if a test fails, or if there is no result in 120 seconds.

### Details

`build.sh` uses the script of the [firmware](../samples/firmware.md#nuttx) sample, with the same configurations. So the end-to-end tests check the same firmware that a user builds. It adds:

- The options in `configs`. `cli.conf` is for the end-to-end tests, and `suite.conf` for the others. `mps2-an521.conf` is for a board that is only for tests. `random.conf` allows https in the simulator and in QEMU, which have no hardware for random numbers.
- The program in `apps/testing/ocre`. NuttX starts it instead of the shell, and it runs one of the tests, with everything in RAM. For the end-to-end tests, there are only a few commands for the pipes, which the shell of NuttX does not have: `yes`, `seq`, `head` and `tail`. Another one, `request`, sends any bytes to `ocred`, as a client in another language could do.

All the programs of NuttX are linked together, so each build has only one test.

If a commit changes the `wasm-micro-runtime` submodule, also set `SYSTEM_OCRE_WAMR_VERSION` in `nuttx/ocre/Kconfig`. `build.sh` checks this.

These tests need [QEMU 9.2 or newer](../boards/nuttx/simulator_and_qemu.md#build).

## Examples of the documentation

The programs and commands in `docs/vfs` are tests. `tests/system/docs/examples.py` reads the pages, and a comment before each block says what it is. The comments are described at the top of that script. A program or an `ocre run` without a comment is an error, so a new example cannot be forgotten.

| Examples | Tested by |
|----------|-----------|
| Commands with `ocre run`, and their output | The class `Documentation` of the [end-to-end tests](#end-to-end-tests) |
| Applications that use the Ocre Library | `test_docs`, on Linux |
| The driver of [Writing a driver](../vfs/WritingDrivers.md), and the program for the button | `vfs.c`, on Linux and Zephyr |

They need the WASI SDK. To run only the commands, with Ocre built in the directory `build`:

```sh
python3 tests/system/cli/test_cli.py daemonless build/src/programs/daemonless/ocre Documentation
```

## Programs for the containers

Most tests use the containers from `ocre-sdk`. When these are not enough, there are small programs in `tests/system/apps`. Each `NAME.c` has a `NAME_wasm.h` with the program in the array `NAME_wasm`. The tests include it, so the same test also works on a board.

After changing a program, update its header from the build directory of `tests/system/posix`, and commit both files:

```sh
make test-apps
```

To add a program, write its source, and add its name to the list in `tests/system/apps/apps.cmake`.

The programs that use the C library, such as `vfs.c`, are too large for this. They are in `libc_apps.cmake`, and are built together with the tests.

The CI does the same, and fails if this changes a header. Another version of the WASI SDK can build something different, so use the one of the [devcontainer](../Devcontainers.md).
