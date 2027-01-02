<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# System tests

This page is for everybody who changes Ocre. It shows how to build and run the system tests, and how to add one. To choose which tests to run for a change, check the [test overview](README.md).

The system tests test Ocre as a whole, with the runtime engine and real containers.
By default, they build Ocre without instrumentation.

They run on Linux, NuttX and Zephyr.

The same tests are also used for the memory [leak checks](LeakChecks.md) and for the [coverage reports](CoverageReports.md).
There, Ocre is built with instrumentation, so it is not the same build.

These tests call the API of Ocre, on [Linux](#linux), [NuttX](#nuttx) and [Zephyr](#zephyr). The [end-to-end tests](EndToEndTests.md) use the finished programs, as a user does.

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
- `test_*.sanitizer`: with a [sanitizer](README.md#sanitizers), its reports from all the processes of the test. Only if there are any, and then the test fails
- `test_*.testpass` or `test_*.testfail`: copy of the results, depending on the result. These are used for the summary.

A test program also fails if one of its processes is still there 30 seconds after its end, for example a daemon. Then this process is killed, so that the next test can start.

A test program that does not finish in 300 seconds fails. The [end-to-end tests](EndToEndTests.md) have 660 seconds, and 960 seconds over the network. Only `test_cli_connection`, which is a small part of them, has 300 too. Set the `OCRE_TEST_TIMEOUT` environment variable to change all of these limits. With 0, there is no limit, for example for a debugger.

`make` runs a test program again if its program, its script or a page that it reads has changed.

The test programs share the same Ocre working directory, so `make` never runs two of them at the same time.

You can also run one test program `test_*` alone. Run it from the `ocre` subdirectory of the build directory, because it looks for the images in `./src/ocre/var/lib/ocre/`:

```sh
cd ocre
../test_lib
```

### Details

These are the test programs. Each one is built from the file with the same name in `tests/system`, such as `lib.c`:

| Program | What it tests |
|---------|---------------|
| `test_lib` | The functions that initialize the library, and [the check of signatures](#signatures) |
| `test_ocre` | The contexts: how they are created and destroyed |
| `test_context` | One context: it creates the containers, and manages their lifetime |
| `test_container` | The functions of one container |
| `test_input_output` | The redirection of the standard streams of the containers |
| `test_vfs` | The [virtual files](../../using/vfs/README.md) and the POSIX timers of the Ocre SDK, also with a container that tries to get out of what it was given, and with [random calls](#random-calls) |

`make run-systests` also runs `test_docs`, which is not a program: it is `tests/system/docs/examples.py`, with the [examples of the documentation](#examples-of-the-documentation). Its results are in `test_docs.log`, as for the others. It also runs `test_install`: this builds a small application, `install.c`, only with the files that `make install` gives, and runs it. And it runs `test_samples`: `samples.sh`, which checks what the samples do if something is missing.

Check the source code of the tests for more details.

### Random calls

In `test_vfs`, a container calls the functions for files with random arguments. After each run, the test checks that the host still works, and that nothing outside of the container has changed. The numbers come from a seed, which is in the output, so the same run can be repeated. To look for errors for longer, use other seeds, and also a [sanitizer](README.md#sanitizers):

```sh
OCRE_TEST_RANDOM_SEED=1000 OCRE_TEST_RANDOM_RUNS=500 ../test_vfs
```

With threads, a run is not exactly the same each time.

### Signatures

The [signatures of the images](../../using/SignedImages.md) are checked by OpenSSL on Linux, and by two versions of Mbed TLS on NuttX and Zephyr. So the suite `lib` gives all of them the same keys, hashes and signatures, which are in `tests/signatures`. Most are from [Project Wycheproof](https://github.com/C2SP/wycheproof), and `make_wycheproof.py` creates their files again. This takes about a minute in QEMU, and some minutes on a real board.

### Daemon and client

The tests for the [daemon](../../using/modes/daemon.md) are in `tests/system/posix-ipc`. They are built and run in the same way, just replace the directory in the instructions above.

`test_context`, `test_container` and `test_input_output` are the same as above, but use the client library instead of the Ocre Library. There is also `test_ocred`, which tests the behavior of the daemon and of the command line. A new daemon is started for each test case, and it has to exit cleanly in the end.

To also check for memory errors, leaks and undefined behavior in the daemon and in the client, configure it with:

```sh
cmake -DSANITIZER=ON ..
```

### Daemonless

The tests for the [daemonless](../../using/modes/daemonless.md) program are in `tests/system/posix-daemonless`. As for the daemon, `test_context`, `test_container` and `test_input_output` are the same as for the Ocre Library, and `test_daemonless` tests what is specific to this program: the containers that outlive the command, their processes and control sockets, and the behavior when more than one process uses the same working directory. The `SANITIZER` option is also available.

## NuttX

### Build and run

Use the `nuttx` [Devcontainer](../../building/Devcontainers.md), or a Linux host with the packages of its Dockerfile. From the root of the repository, build one test for the simulator, and run it:

```sh
tests/system/nuttx/build.sh sim context
tests/system/nuttx/run.sh sim
```

The first time, `build.sh` downloads NuttX to the `build` directory. After that, only what changed is built again. Use a different directory for each board, as the last argument of both scripts. Otherwise, everything is built again when the board changes.

To build and run all of them, and also the [end-to-end tests](EndToEndTests.md):

```sh
tests/system/nuttx/run_suites.sh sim
```

These are the tests:

- `lib`, `ocre`, `context`, `container` and `input_output`: the same as on the other platforms
- `client_context`, `client_container` and `client_input_output`: three of them again, with the [client library](../../building/application/ClientLibrary.md) and `ocred`
- `vfs`: the virtual files and the POSIX timers of the Ocre SDK. `build.sh` also builds the programs of its containers, with the WASI SDK. In QEMU, there are fewer [random calls](#random-calls), as on Zephyr
- `programs`: programs that use Ocre one after the other
- `download`: the download of images, from a server in the same device
- `unit`: the [unit tests](UnitTests.md#nuttx-and-zephyr)

And these are the boards:

- `sim`: the simulator, which is a program for Linux
- `mps2-an521`: an emulated Arm Cortex-M33 in QEMU, the same one that is used for Zephyr
- `qemu-armv7a`: an emulated Arm Cortex-A7 in QEMU, only for the [end-to-end tests](EndToEndTests.md)

NuttX does not exit when the tests finish. So, `run.sh` stops it when they print the result. It fails if a test fails, or if there is no result in 300 seconds. `run_suites.sh` waits up to 600 seconds, because some of the computers of CI are slow.

### Details

`build.sh` uses the script of the [firmware](../../building/samples/firmware.md#build-it-for-nuttx) sample, with the same configurations. So the end-to-end tests check the same firmware that a user builds. It adds:

- The options in `configs`. `cli.conf` is for the end-to-end tests, and `suite.conf` for the others. `mps2-an521.conf` is for a board that is only for tests. The simulator has no hardware for random numbers, and an option in `suite.conf` allows the driver `random` there. `cli.conf` does not have it: there, the test checks that the container is not created.
- The program in `apps/testing/ocre`. NuttX starts it instead of the shell, and it runs one of the tests, with everything in RAM. For the end-to-end tests, there are only a few commands for the pipes, which the shell of NuttX does not have: `yes`, `seq`, `head` and `tail`. Another one, `request`, sends any bytes to `ocred`, as a client in another language could do.

All the programs of NuttX are linked together, so each build has only one test.

If a commit changes the `wasm-micro-runtime` submodule, also set `SYSTEM_OCRE_WAMR_VERSION` in `nuttx/ocre/Kconfig`. `build.sh` checks this.

These tests need [QEMU 9.2 or newer](../../building/boards/nuttx/qemu.md#build).

## Zephyr

### Build and run

This needs the tools and the west workspace of [Building for Zephyr](../../building/Zephyr.md). Run the commands of this section from the root of the repository, which is the directory `ocre-runtime` of the workspace.

To build the Zephyr system tests for the `native_sim/native/64` board:

```sh
west build -p always -b native_sim/native/64 tests/system/zephyr/context
```

Replace `context` with `container`, `input_output`, `lib`, `ocre`, `shell`, `unit` or `vfs` to build different tests:

- `tests/system/zephyr/lib` - Tests the general library initialization functions, and [the check of signatures](#signatures)
- `tests/system/zephyr/ocre` - Tests the Ocre library and management of contexts
- `tests/system/zephyr/context` - Tests context functionality, creating and managing the lifetime of containers
- `tests/system/zephyr/container` - Tests the specific functionality of a container
- `tests/system/zephyr/input_output` - Tests the redirection of the standard streams of the containers
- `tests/system/zephyr/shell` - Tests the `ocre` command of the monolithic mode, with several shells at the same time
- `tests/system/zephyr/vfs` - Tests the [virtual files](../../using/vfs/README.md) and the POSIX timers of the Ocre SDK
- `tests/system/zephyr/unit` - The [unit tests](UnitTests.md#nuttx-and-zephyr)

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
`west build -t run`. It fails if a test fails, or if the tests do not finish in 600 seconds:

```sh
tests/system/zephyr/run.py
```

To build and run several of them, one after the other, as CI does. Without names, it runs all of them, but not the [end-to-end tests](EndToEndTests.md), which have their own commands:

```sh
tests/system/zephyr/run_suites.sh native_sim/native/64 lib ocre context
```

This also fails if the tests that ran are not the ones of the suite, or if there was no test.

They can also be built for the `b_u585i_iot02a` and `esp32s3_devkitc/esp32s3/procpu` boards. `vfs` is only prepared for the first one, and `unit` also for `pico_plus2/rp2350b/m33_0/w`. As with the demo sample, flash
`build/zephyr/merged.hex` or `merged.bin`, which has the program and the images, and read the result on the serial port.

### Details

Each test is a separate program. Run the build command for one test at a time, then execute `west build -t run` to run that specific test.

## Where each test program runs

Every test program runs on Linux, NuttX and Zephyr, in the simulators and in QEMU. Those that only use the API also run with the clients: the daemon, daemonless, and `ocred` of NuttX. Each exception is in `tests/system/suites.py`, with its reason:

```python
("programs", LINUX + ZEPHYR, "Only on NuttX, several programs have the same variables"),
```

The names are the ones of the files and directories in `tests/system`. This command compares them with what CI really starts, which is in the `CMakeLists.txt` of the three directories for Linux, and in the workflows of NuttX and Zephyr:

```sh
tests/system/suites.py check
```

It needs no build, and CI runs it for each pull request. It fails if a test program does not run somewhere and there is no reason, and also if a reason is not right anymore. In the workflows, `exclude:` and `if: false` are not allowed, because they could hide a suite. For example, for a new file `tests/system/network.c`:

```text
CI does not run 'network' on nuttx (sim). If this is right, add the reason to suites.py.
```

### Add a test program

Most of the time, a new case in one of the existing files is enough. It runs everywhere without any other change. For a new file `tests/system/NAME.c`, with a `main()` as the others:

1. Linux: add `NAME` to `OCRE_TESTS`, and `test_NAME.testpass` to `run-systests`, in `tests/system/posix/CMakeLists.txt`. If it only uses the API, do the same in `posix-ipc` and `posix-daemonless`.
2. NuttX: add `NAME` to `suites` in `.github/workflows/nuttx-systests.yml`, for the simulator and for QEMU. `client_NAME` is the same file with the client. There is nothing to add in `tests/system/nuttx`.
3. Zephyr: create `tests/system/zephyr/NAME` with the files of another suite there, and add `NAME` to `suites` in `.github/workflows/zephyr-systests.yml`.
4. If it cannot run somewhere, add the reason to `SKIPS` in `suites.py`. That it fails there is not a reason.

Without arguments after the board, the scripts `run_suites.sh` of NuttX and Zephyr run everything that is not an exception. The one of Zephyr does not run `cli`.

If only one case cannot run on a system, use `SKIPPED_TEST()` with the reason, as in the [unit tests](UnitTests.md#exceptions). Then it is in the results as ignored. Do not put its `RUN_TEST()` into an `#ifdef`, because nobody would see that it is missing: `suites.py check` refuses it.

## Examples of the documentation

The programs and commands in the pages about [virtual files](../../using/vfs/README.md) are tests. `tests/system/docs/examples.py` has the list of these pages and reads them, and a comment before each block says what it is. The comments are described at the top of that script. A program or an `ocre run` without a comment is an error, so a new example cannot be forgotten.

| Examples | Tested by |
|----------|-----------|
| Commands with `ocre run`, and their output | The class `Documentation` of the [end-to-end tests](EndToEndTests.md) |
| Applications that use the Ocre Library | `test_docs`, on Linux |
| The driver of [Writing a VFS driver](../../building/application/WritingDrivers.md), and the program for the button | `vfs.c`, on Linux, NuttX and Zephyr |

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

The CI does the same, and fails if this changes a header. Another version of the WASI SDK can build something different, so use the one of the [devcontainer](../../building/Devcontainers.md).
