<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Unit tests

Unit tests check one component of Ocre at a time. The components around it are replaced by small fakes, so it is easy to test what happens when something fails. They do not need a runtime engine or any image, so they are quick to build and run.

Currently, these only run on Linux. They are built with the address and undefined behavior sanitizers. To look for [data races](README.md#sanitizers) instead, add `-DSANITIZER=thread`.

To test Ocre as a whole, check the [System Tests](SystemTests.md).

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

If a test fails, its output is printed and the command fails. The logs are in the build directory, in the same way as in the system tests.

## Details

| Directory | Component | Replaced by a fake |
| --------- | --------- | ------------------ |
| `tests/unit/ocre` | Ocre Library: life cycle of the library, contexts and containers | The runtime engine |
| `tests/unit/shell` | Command line: options and commands | The Ocre Library |
| `tests/unit/platform` | POSIX platform. All the implementations of `ocre_platform_load_file()` run the same tests. | |
| `tests/unit/posix-ipc` | Messages and sockets between the client and the daemon, and the PID file | |
| `tests/unit/vfs` | [Virtual files](../vfs/Internals.md): the core and each driver, also the ones for Zephyr | The container, and the functions of Zephyr |
| `tests/unit/common` | Helpers for the tests | |

The fake runtime engine is in `tests/unit/ocre/fake_runtime.c`. It runs no code: a container just waits until the test tells it to exit. It also checks that Ocre calls the runtime engine in the order described in `ocre/runtime/vtable.h`.

### Adding a test

Test what the headers and the documentation define, and not how it is implemented. Use `ocre_add_unit_test()` to add a new test program in the `CMakeLists.txt` of the component.

- To test the lack of memory, use `fail_alloc_start()`.
- To replace a function of the C library, add it to `WRAP` and define `__wrap_function()` in the test.
- To test a function that blocks, call it in a `struct worker`. `worker_wait_blocked()` waits until it is really blocked. Never use `sleep()` for this.

### Known bugs

A test that fails because of a bug that is not fixed yet starts with `KNOWN_BUG()`. It is reported as ignored, with the reason. Remove this line when the bug is fixed.

To reproduce the bug, run the test anyway. For example, for `test_name` in `test_shell`:

```sh
cd shell
OCRE_TEST_KNOWN_BUG=test_name ./test_shell
```

Some of these tests crash or never finish.
