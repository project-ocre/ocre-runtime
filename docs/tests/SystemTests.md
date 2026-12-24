<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# System tests

System Tests are tests designed to test the entire system as a black box,
including all components and dependencies.
We usually build it in release mode, so we test exactly what we are delivering.

Currently, these are available for POSIX and Zephyr platforms.

However, these are also sometimes reused for memory [leak checks](LeakChecks.md) and [source code coverage generation](CoverageReports.md).
In these cases, Ocre needs to be built with instrumentation so it is not testing the release build.
For more information on those, refer to their specific documentation.

To test a component without the others, check the [Unit Tests](UnitTests.md).

These tests are configured in the CI workflows as a quality gate. All PRs must pass all of them.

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

The last lines of the output will be something like:

```
--------------------------
OVERALL UNITY TEST SUMMARY
--------------------------
51 TOTAL TESTS 0 TOTAL FAILURES 0 IGNORED
```

If a test fails, its output is printed and the command fails. For each test program, there are also these files in the build directory:

- `test_*.log`: results of the tests, and the output of the containers
- `test_*.err`: messages from Ocre
- `test_*.testpass` or `test_*.testfail`: copy of the results, depending on the result. These are used for the summary.

A test program that does not finish in 300 seconds fails. Set the `OCRE_TEST_TIMEOUT` environment variable to change this.

The test programs share the same Ocre working directory, so `make` never runs two of them at the same time.

You can also run the individual test executable binaries `test_*`. Run them from the `ocre` subdirectory of the build directory, because they look for the images in `./src/ocre/var/lib/ocre/images/`:

```sh
cd ocre
../test_lib
```

### Details

The individual test binaries:

- `test_lib`
- `test_ocre`
- `test_context`
- `test_container`
- `test_input_output`

Follow a similar pattern. `test_lib` is testing the general library initialization functions.
`test_ocre` initializes the Ocre library, and tests the functionality of management of contexts.
`test_context` instantiates a context and tests its functionality, creating and managing the lifetime of the containers.
`test_container` tests the specific functionality of a specific container.
`test_input_output` tests the redirection of the standard streams of the containers.

Please, refer to their source code for more details.

### Daemon and client

The tests for the [daemon](../programs/daemon.md) are in `tests/system/posix-ipc`. They are built and run in the same way, just replace the directory in the instructions above.

`test_context`, `test_container` and `test_input_output` are the same as above, but use the client library instead of the Ocre Library. There is also `test_ocred`, which tests the behavior of the daemon and of the command line. A new daemon is started for each test case, and it has to exit cleanly in the end.

To also check for memory errors and leaks in the daemon and in the client, configure it with:

```sh
cmake -DSANITIZER=ON ..
```

### Daemonless

The tests for the [daemonless](../programs/daemonless.md) program are in `tests/system/posix-daemonless`. As for the daemon, `test_context`, `test_container` and `test_input_output` are the same as for the Ocre Library, and `test_daemonless` tests what is specific to this program: the containers that outlive the command, their processes and control sockets, and the behavior when more than one process uses the same working directory. The `SANITIZER` option is also available.

## Zephyr

### Build and run

To build the Zephyr system tests for the `native_sim_64` board:

```sh
west build -p always -b native_sim/native/64 tests/system/zephyr/context
```

Replace `context` with `container`, `input_output`, `lib`, `ocre` or `shell` to build different tests:

- `tests/system/zephyr/lib` - Tests the general library initialization functions
- `tests/system/zephyr/ocre` - Tests the Ocre library and management of contexts
- `tests/system/zephyr/context` - Tests context functionality, creating and managing the lifetime of containers
- `tests/system/zephyr/container` - Tests the specific functionality of a container
- `tests/system/zephyr/input_output` - Tests the redirection of the standard streams of the containers
- `tests/system/zephyr/shell` - Tests the `ocre` command of the firmware, with several shells at the same time

To run the test:

```sh
west build -t run
```

The last lines of the output will be something like:

```
-----------------------
25 Tests 0 Failures 0 Ignored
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
`west build -t run`. It fails if a test fails, or if the tests do not finish in 60 seconds:

```sh
tests/system/zephyr/run.py
```

They can also be built for the `b_u585i_iot02a` board. As with the demo sample, flash `build/zephyr/merged.hex`, which has the
program and the images, and read the result on the serial port.

### Details

Each test must be run individually. Run the build command for one test at a time, then execute `west build -t run` to run that specific test.

## Programs for the containers

Most tests use the containers from `ocre-sdk`. When these are not enough, there are small programs in `tests/system/apps`. Each `NAME.c` has a `NAME_wasm.h` with the program in the array `NAME_wasm`. The tests include it, so the same test also works on a board.

After changing a program, update its header from the build directory of `tests/system/posix`, and commit both files:

```sh
make test-apps
```

To add a program, write its source, and add its name to the list in `tests/system/apps/apps.cmake`.

The CI does the same, and fails if this changes a header. Another version of the WASI SDK can build something different, so use the one of the [devcontainer](../Devcontainers.md).

### Telnet

`tests/system/zephyr/telnet.py` connects to the `firmware` sample with telnet, and checks the `ocre` commands there. This only works on `native_sim`, with the network of the computer. From the directory of the west workspace:

```sh
west build -p always -b native_sim/native/64 ocre-runtime/src/samples/firmware/zephyr -- "-DEXTRA_CONF_FILE=boards/overlay-nsos.conf;../../../../tests/system/zephyr/telnet.conf" "-DOCRE_SDK_PRELOADED_IMAGES=cat.wasm"
ocre-runtime/tests/system/zephyr/telnet.py
```
