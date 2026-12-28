<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Coverage reports

This page is for everybody who changes Ocre. It shows how to find out which lines of the code the tests execute.

The coverage reports use the coverage mapping of clang.
They build an instrumented version of Ocre, and run these tests with it, all of them on Linux:

- The [unit tests](UnitTests.md)
- The [system tests](SystemTests.md#linux) of the library, of the daemon and of daemonless. They include the [end-to-end tests](EndToEndTests.md#on-linux) of the `ocre` command in both modes

The tests on NuttX and on Zephyr, and the ones of the OCI image, are not in the report. So it only has the code that a Linux build compiles: check [what is in the report](#what-is-in-the-report).

CI creates the same report for each pull request: check the [results](../GithubWorkflows.md#results).

Ocre needs other compile options for this, so the reports have their own build:

## Build and run

Create a build directory and navigate to it:

```sh
mkdir tests/coverage/build
cd tests/coverage/build
```

Configure the cmake project. Note that `..` points to `tests/coverage`:

```sh
cmake ..
```

To build, run the tests and generate the report:

```sh
make
```

If the command was successful, the coverage report is inside `coverage` in the `build` directory. Open `coverage/index.html`.

To get a summary with the coverage of each file in `report.md`, execute:

```sh
make report.md
```

Each of these commands runs all the tests. To get both reports with a single run, use `make reports`.

## What is in the report

The total at the end of the report is not the coverage of all of `src`. It is the coverage of the files that the tests on Linux compile:

| Code | In the report |
|------|---------------|
| The library, the programs for Linux, the command line, the control protocol, the virtual files, the platform code for Linux in `src/platform/posix`, and the samples that run on Linux | Yes |
| Code that only NuttX and Zephyr use, and that has unit tests on Linux: the drivers `gpio` and `mmio`, the drivers `messages`, `stream` and `pipe` in memory, `file_alloc_read.c`, `src/programs/common/execute.c`, and the downloads, the pins and the lock of Zephyr | Yes, but only from the unit tests. The files for Zephyr are compiled with fake headers, so the real calls of Zephyr are not measured |
| The rest of `src/platform/zephyr`, all of `src/platform/nuttx`, the server for both systems in `src/programs/monolithic`, the programs in `src/programs/nuttx`, the command and the start of the server in `src/programs/zephyr`, and the `firmware` sample | No |

The [system](SystemTests.md) and [end-to-end](EndToEndTests.md) tests on NuttX and Zephyr execute the code of the last row, but their builds do not measure it. So a file without a number is not a file without a test.
