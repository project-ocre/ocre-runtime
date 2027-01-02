<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Unit tests

This page is for everybody who changes Ocre. It shows how to build and run the unit tests, and how to add one.

Unit tests check one component of Ocre at a time. The components around it are replaced by small fakes, so it is easy to test what happens when something fails. They do not need a runtime engine or any image, so they are quick to build and run.

All of them run on Linux, also [with 32 bits](#32-bits). Many of them also run [on NuttX and Zephyr](#nuttx-and-zephyr). Some of them test code for these two: what both have in common, and a part of `src/platform/zephyr`, with fakes of the functions of Zephyr. For `src/platform/nuttx`, there is only one, for the random numbers. The [system tests](SystemTests.md#nuttx) test the rest. On Linux, they are built with the address and undefined behavior sanitizers. To look for [data races](README.md#sanitizers) instead, add `-DSANITIZER=thread` to the `cmake` command.

To test Ocre as a whole, check the [System tests](SystemTests.md).

## Build and run

Create a build directory and navigate to it:

```sh
mkdir tests/unit/build
cd tests/unit/build
```

Configure the cmake project, then build and run all the tests:

```sh
cmake ..
make -j run-unittests
```

If a test fails, its output is printed and the command fails. The logs have the same names as [in the system tests](SystemTests.md#build-and-run). They are in the build directory, in the subdirectory of each component, such as `shell/test_shell.log`.

## 32 bits

Most boards have a processor with 32 bits. There, a `size_t`, a `long` and a pointer have 32 bits, and on Linux also an `off_t`. To find errors that only happen then, build all the tests for it, on a computer with x86-64:

```sh
cmake -DCMAKE_C_FLAGS="-m32 -O1" ..
make -j run-unittests
```

Use another build directory than for the normal tests. Without `-O1`, it also works, but the signatures of the images take several minutes. This needs the Linux [Devcontainer](../../building/Devcontainers.md), or the packages and the two links of its Dockerfile. On a computer with Arm, including a Mac, the Devcontainer does not have them, and an emulator does not work well: the sanitizer hangs, and the tests that look at the threads in the kernel see the ones of the emulator. CI runs them for each pull request.

## NuttX and Zephyr

The list of the tests is `tests/unit/boards.inc`. It says which ones also run on the boards, and why the others do not. The ones for the boards are together in one program, `tests/system/unit.c`, which is the suite `unit` of the [system tests](SystemTests.md). Build it and run it as the other suites there, from the root of the repository:

```sh
# NuttX
tests/system/nuttx/run_suites.sh sim unit
tests/system/nuttx/run_suites.sh mps2-an521 unit

# Zephyr
tests/system/zephyr/run_suites.sh native_sim/native/64 unit
tests/system/zephyr/run_suites.sh mps2/an521/cpu0 unit
```

They use the same Ocre Library as the rest of the firmware, with the configuration and the C library of the board. So they find what is different there: 32 bits, the alignment, the size of the stack, or a limit.

- The compiler includes `tests/unit/common/board_test.h` before each test. It gives other names to `main()`, `setUp()` and `tearDown()`, so the tests do not change.
- The firmware has the files that the tests read, such as the ones in `data`.
- The linker replaces `malloc()`, the runtime engine, and the functions of `UNIT_TEST_WRAP()` in the whole firmware.

## Details

| Directory | Component | Replaced by a fake |
| --------- | --------- | ------------------ |
| `tests/unit/ocre` | Ocre Library: life cycle of the library, contexts and containers | The runtime engine |
| `tests/unit/ocre/oci` | OCI images: names, needs, and the format, also with files that are wrong on purpose: a path with `..`, a size that is not right, the same key twice, a small file that becomes very large. Also the storage: load, save, list and remove. The images in `data` were made by `data/make_images.sh`, and the signatures by `data/make_signatures.py`. More than 1000 other signatures, right and wrong ones, are from [Project Wycheproof](https://github.com/C2SP/wycheproof). They are in `tests/signatures`, because the [system tests](SystemTests.md#details) check them with the libraries of NuttX and Zephyr | |
| `tests/unit/shell` | Command line: options and commands | The Ocre Library |
| `tests/unit/platform` | POSIX platform. All the implementations of `ocre_platform_load_file()` run the same tests. Also the download of images, for Linux and for Zephyr, but not for NuttX | The HTTP client and TLS of Zephyr |
| `tests/unit/posix-ipc` | Messages and sockets between the client and the daemon, the server of a control socket, and the PID file | |
| `tests/unit/programs` | Parts of the programs. For Linux: what is kept on the disk for each container, its process, and the default working directory of daemonless. For NuttX and Zephyr: how the server executes the requests. For all of them: the errors in the client library | |
| `tests/unit/vfs` | The [parts of the virtual files](../../how-it-works/VirtualFiles.md#the-parts): the core and each driver, also the ones that are only for NuttX and Zephyr, where the pins are the ones of Zephyr | The container, and the functions of Zephyr |
| `tests/unit/common` | Helpers for the tests | |

The fake runtime engine is in `tests/unit/ocre/fake_runtime.c`. It runs no code: a container just waits until the test tells it to exit. It also checks that Ocre calls the runtime engine in the order described in `ocre/runtime/vtable.h`.

### Adding a test

Test what the headers and the documentation define, and not how it is implemented. Use `ocre_add_unit_test()` to add a new test program in the `CMakeLists.txt` of the component.

Then add a line to `tests/unit/boards.inc`. Without it, CMake fails.

- Does the test only need C, files, memory, threads or the fake runtime engine? Then use `UNIT_TEST()`, with its name and its file. The next build for NuttX and Zephyr has it.
- If it needs another source file, for example a helper, this file is not in the list. Add it to `target_sources()` in `tests/system/zephyr/unit/CMakeLists.txt`, and to `CSRCS` in `tests/system/nuttx/apps/testing/ocre/Makefile`.
- If only one of the two systems can run it, use `UNIT_TEST_NUTTX()` or `UNIT_TEST_ZEPHYR()`, with the reason.
- If it reads a file of the repository, use `read_repository_file()`, and also add a line with `UNIT_TEST_DATA()`.
- Only if it cannot run on a board, use `UNIT_TEST_ONLY_LINUX()`, below the reason that it has. That it fails there is no reason: find out why.
- For temporary files, use the functions of `common/files.h`, and not `/tmp`. A board has another directory, and no symbolic links. On Zephyr, `fopen()` also does not work for a file.
- For a variable of a thread, use `OCRE_TEST_THREAD_LOCAL`, and not `__thread`. On the boards, only one thread runs the tests.
- A test with threads can use less data and fewer threads on a board, with `#ifdef OCRE_TEST_BOARD_DIRECTORY`. Each thread needs a stack, and some boards only have 230 KB for all of them.
- Use `malloc()` for a large buffer, and not `static`. All the tests are in one firmware, so their static variables are in the RAM of the board at the same time.

These helpers are for all the tests:

- To test the lack of memory, use `fail_alloc_start()`.
- To replace a function of the C library, add it to `WRAP` and define `__wrap_function()` in the test. On the boards, `UNIT_TEST_WRAP()` in `boards.inc` does this, or `UNIT_TEST_WRAP_CALL()` for a system call. Several tests can replace the same function: `common/board_wrap.c` calls the one of the test that runs, or the real one. A function that no other test replaces also needs a line there and in `common/board_test.h`.
- To test a function that blocks, call it in a `struct worker`. `worker_wait_blocked()` waits until it is really blocked. Never use `sleep()` for this. It also works on the boards: each system has its own file that looks at the state of the threads, such as `worker_zephyr.c`.

### Random data

An OCI image comes from the network, so its reader also has a program that gives it random data, with [libFuzzer](https://llvm.org/docs/LibFuzzer.html). It is not a part of `run-unittests`, and needs clang. The first byte of the data chooses the parser. From the build directory:

```sh
make fuzz_oci
mkdir corpus
./ocre/oci/fuzz_oci -max_total_time=600 corpus
```

It stops at the first problem, prints it, and writes the data to a file. To see it again, use this file as the only argument. `corpus` keeps the data that reaches new code, for the next time.

### Known bugs

A test that fails because of a bug that is not fixed yet starts with `KNOWN_BUG()`. It is reported as ignored, with the reason. Remove this line when the bug is fixed.

To reproduce the bug, run the test anyway. For example, for `test_name` in `test_shell`:

```sh
cd shell
OCRE_TEST_KNOWN_BUG=test_name ./test_shell
```

Some of these tests crash or never finish.
