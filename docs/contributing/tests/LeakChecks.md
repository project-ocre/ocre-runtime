<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Leak checks

This page is for everybody who changes Ocre. It shows how to look for memory leaks and memory errors in the Ocre Library.

The memory leak checks use the address and undefined behavior sanitizers of clang.
They build an instrumented version of Ocre, and run these programs with it:

- [mini sample](../../building/samples/mini.md)
- [demo sample](../../building/samples/demo.md)
- [custom runtime engine sample](../../building/application/CustomRuntime.md#the-sample)
- [System tests](SystemTests.md#linux) of the library

Currently, these only run on Linux.

The daemon and daemonless are not a part of these checks. Their system tests have the [`SANITIZER`](README.md#sanitizers) option for this.

Ocre needs other compile options for this, so these checks have their own build:

## Build and run

Create a build directory and navigate to it:

```sh
mkdir tests/leaks/build
cd tests/leaks/build
```

Configure the cmake project. Note that `..` points to `tests/leaks`:

```sh
cmake ..
```

To build and run all the tests and samples, execute:

```sh
make
```

If the sanitizer finds a memory leak or another error, it prints it, and the command fails.
