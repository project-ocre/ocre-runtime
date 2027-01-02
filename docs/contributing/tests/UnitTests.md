<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Unit tests

This page is for everybody who changes Ocre. It shows how to build and run the unit tests, and how to add one.

Unit tests check one component of Ocre at a time. The components around it are replaced by small fakes, so it is easy to test what happens when something fails. They do not need a runtime engine or any image, so they are quick to build and run.

All of them run on Linux, also [with 32 bits](#32-bits), and [on NuttX and Zephyr](#nuttx-and-zephyr), except for the ones with [a reason](#exceptions). Some of them test code for these two: what both have in common, and a part of `src/platform/zephyr` and `src/platform/nuttx`. On Linux, they have fakes of the functions of these systems. The [system tests](SystemTests.md#nuttx) test the rest of these directories. On Linux, they are built with the address and undefined behavior sanitizers. To look for [data races](README.md#sanitizers) instead, add `-DSANITIZER=thread` to the `cmake` command.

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

Every test runs on these two systems, unless it has [a reason](#exceptions) not to. There, all of them are together in one program, `tests/system/unit.c`, which is the suite `unit` of the [system tests](SystemTests.md). Build it and run it as the other suites there, from the root of the repository:

```sh
# NuttX
tests/system/nuttx/run_suites.sh sim unit
tests/system/nuttx/run_suites.sh mps2-an521 unit

# Zephyr
tests/system/zephyr/run_suites.sh native_sim/native/64 unit
tests/system/zephyr/run_suites.sh mps2/an521/cpu0 unit
```

With the complete list, the build and the run take some minutes. To work on a few tests, put their names into the variable `OCRE_UNIT_TESTS`, separated by spaces, and use another build directory. A name that is not in the list is an error. CI and the scripts never set it:

```sh
OCRE_UNIT_TESTS="storage vfs_net" tests/system/nuttx/build.sh sim unit build/few
```

They use the same Ocre Library as the rest of the firmware, with the configuration and the C library of the board. So they find what is different there: 32 bits, the alignment, the size of the stack, or a limit.

- Each test is one object, where only `main()`, `setUp()`, `tearDown()` and the functions that it replaces are visible, with the name of the test before them. So the tests do not change, and they can have a file of the library again with other options.
- The firmware has the files that the tests read, such as the ones in `data`.
- The linker replaces `malloc()`, the runtime engine, and the functions in `replaces` in the whole firmware.

`tests/unit/boards.py` does this. It reads the list of the tests, `tests/unit/unit_tests.py`, for the builds of all three systems.

### Exceptions

To see what does not run on all the systems, and why:

```sh
tests/unit/boards.py exceptions
```

There are two kinds, and both need a reason.

A complete test, in the list. `only` has the systems where it runs, and one of these is the reason:

- `code` is the file under test, if the other systems do not build it. This is checked: when somebody adds this file to the firmware of NuttX or Zephyr, the next build of their tests fails, and asks for the unit test.
- `why` is a text, for everything else.

```python
Test("store", "programs/store.c", only=(LINUX,), code="src/programs/common/store.c"),
Test("system_socket", "posix-ipc/system_socket.c", only=(LINUX,), why="A board has no users"),
```

One case of a test, in its file. `SKIPPED_TEST()` of `common/skipped.h` takes the place of the case. It is in the results of the board as ignored, with the reason:

```c
#ifndef __ZEPHYR__
static void test_call_ended_by_a_signal(void)
{
	...
}
#else
SKIPPED_TEST(test_call_ended_by_a_signal, "Zephyr has no signals")
#endif
```

It is only for what the system cannot do. This can also be an error of the system that we accept and do not want to correct: for example, Zephyr ignores `O_EXCL`. For an error that we still want to correct, use [`KNOWN_BUG()`](#known-bugs). That a test fails on a board is not a reason: find out why. Many features of NuttX and Zephyr are only disabled by default, and can be enabled in `tests/system/nuttx/configs/unit.conf` and `tests/system/zephyr/unit/prj.conf`.

CI checks all of this without a build, and so does each build. To do it alone:

```sh
tests/unit/boards.py check
```

It fails if a test is not in the list, if an exception has no reason, or if there is an `#if` around `RUN_TEST()` or around a `return` in `main()`, because nobody would see such an exception. Only an `#if` with the `options` of the test is allowed, because they are the same on all the systems.

## Details

| Directory | Component | Replaced by a fake |
| --------- | --------- | ------------------ |
| `tests/unit/ocre` | Ocre Library: life cycle of the library, contexts and containers | The runtime engine |
| `tests/unit/ocre/oci` | OCI images: names, needs, and the format, also with files that are wrong on purpose: a path with `..`, a size that is not right, the same key twice, a small file that becomes very large. Also the storage: load, save, list and remove. The images in `data` were made by `data/make_images.sh`, and the signatures by `data/make_signatures.py`. More than 1000 other signatures, right and wrong ones, are from [Project Wycheproof](https://github.com/C2SP/wycheproof). They are in `tests/signatures`, because the [system tests](SystemTests.md#details) check them with the libraries of NuttX and Zephyr | |
| `tests/unit/shell` | Command line: options and commands | The Ocre Library |
| `tests/unit/platform` | The functions of each platform. All the implementations of `ocre_platform_load_file()` run the same tests. Also the download of images, for Linux and for Zephyr, but not for NuttX | The HTTP client and TLS of Zephyr |
| `tests/unit/posix-ipc` | Messages and sockets between the client and the daemon, the server of a control socket, and the PID file | |
| `tests/unit/programs` | Parts of the programs. For Linux: what is kept on the disk for each container, its process, and the default working directory of daemonless. For NuttX and Zephyr: how the server executes the requests. For all of them: the errors in the client library | |
| `tests/unit/vfs` | The [parts of the virtual files](../../how-it-works/VirtualFiles.md#the-parts): the core and each driver, also the ones that are only for NuttX and Zephyr, where the pins are the ones of Zephyr | The container, and the functions of Zephyr |
| `tests/unit/common` | Helpers for the tests | |

The fake runtime engine is in `tests/unit/ocre/fake_runtime.c`. It runs no code: a container just waits until the test tells it to exit. It also checks that Ocre calls the runtime engine in the order described in `ocre/runtime/vtable.h`.

### Adding a test

Test what the headers and the documentation define, and not how it is implemented.

Write the file in the directory of the component, with a `main()` as the others. Then add one line to `tests/unit/unit_tests.py`:

```python
Test("detach_keys", "ocre/detach_keys.c"),
```

Now it runs on Linux, NuttX and Zephyr. The `CMakeLists.txt` of the directory takes the line too, and the libraries there are for all its tests.

The line can also have:

| Name | What it is for |
|------|----------------|
| `sources` | Other files that only belong to this test, such as a fake, or a file of `src` that is built again with other options |
| `options` | Options of the compiler for all of these files, such as `"CONFIG_OCRE_KEEP_CONTAINERS"` |
| `replaces` | Functions that the test replaces for all the code. The test defines `__wrap_function()`, and can call `__real_function()` |
| `linux_sources`, `board_sources` | As `sources`, but only for Linux or only for the boards |
| `only`, with `code` or `why` | For [an exception](#exceptions) |

If a test reads a file of the repository, use `read_repository_file()`, and add the file to `DATA` in the same list. A helper for several tests is in `HELPERS`.

The test has to work on a small board too:

- For temporary files, use the functions of `common/files.h`, and not `/tmp`. A board has another directory, and no symbolic links. On Zephyr, `fopen()` also does not work for a file.
- For a pipe, use `make_pipe()` of `common/make_pipe.h`, or `make_short_pipe()` if the test closes one end to see what the other one does. For a connection, use `make_connection()`. Zephyr has no `pipe()` and no `dup()`. To use up the file descriptors, take `take_fd()` of `common/take_fd.h`.
- If a test has to know how much fits into the pipe, use `make_pipe_with_space()`.
- There is no `ioctl()` in the firmware of Zephyr, so a test cannot ask how much is still in a pipe. Replace `read()` and `write()`, and count it. Check `ocre/paste.h`.
- For a variable of a thread, use `OCRE_TEST_THREAD_LOCAL`, and not `__thread`. On the boards, only one thread runs the tests. If each thread needs its own value, use `common/thread_value.h`.
- To read what was printed, use `common/capture.h`.
- A test with threads can use less data and fewer threads on a board, with `#ifdef OCRE_TEST_BOARD_DIRECTORY`. Each thread needs a stack, and some boards only have 230 KB for all of them.
- To check one signature takes about a second on a real board. If a test does this very often, it can take only some of the steps there, as `IS_SLOW` in `ocre/oci/signatures.c` does. Linux and the simulators still have to run all of them.
- Use `malloc()` for a large buffer, and not `static`. All the tests are in one firmware, so their static variables are in the RAM of the board at the same time. To find out if they still fit, the suite has only 520 KB of RAM on `mps2/an521/cpu0` with Zephyr, as the Raspberry Pi Pico 2.
- The ESP32-S3 has even less internal RAM, but a lot of external RAM. With Zephyr, `malloc()` gets only about 110 KB of the internal one. So use `ocre_platform_malloc()` for more than 4 KB: it takes the external RAM.
- For a time in nanoseconds that several threads use, take `common/shared_time.h`. A processor with 32 bits cannot read or write it at once, and Zephyr has no atomic functions for 64 bits.

These helpers are for all the tests:

- `tearDown()` also runs if `setUp()` has failed in the middle. All the tests of a board are one program, so it must not wait or crash then. Set the variables that `tearDown()` uses before anything that can fail.
- To test the lack of memory, use `fail_alloc_start()`. On a board, the functions of the system use the same `malloc()`. If one of them is not a part of the test, put it between `fail_alloc_pause(true)` and `fail_alloc_pause(false)`.
- To replace a function, also one of the C library, add it to `replaces` and define `__wrap_function()` in the test. Several tests can replace the same one. On a board, `common/board_wrap.c` calls the one of the test that runs, or the real one. It needs one line for each function, and the check of the list tells you if it is missing.
- If a loop has to wait for another thread or for the network, call `usleep()` in it. In the simulator of Zephyr, the time stands still while the program computes, and on NuttX a thread with a lower priority would never run.
- For a directory of the system that is not the one of the test, use `HOST_DIRECTORY` and `OTHER_HOST_DIRECTORY` of `common/files.h`. Zephyr has no `/tmp` and no `/dev`.
- To test a function that blocks, call it in a `struct worker`. `worker_wait_blocked()` waits until it is really blocked, and `worker_count_threads()` tells how many threads there are. Never use `sleep()` for this. It also works on the boards: each system has its own file that looks at the state of the threads, such as `worker_zephyr.c`.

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
