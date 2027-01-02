<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Coverage reports

This page is for everybody who changes Ocre. It shows how to find out which lines of the code the tests execute.

CI creates one report for each pull request, with all the systems together: check the [results](../GithubWorkflows.md#results). It has these tests:

- On Linux, the [unit tests](UnitTests.md), and the [system tests](SystemTests.md#linux) of the library, of the daemon and of daemonless. They include the [end-to-end tests](EndToEndTests.md#on-linux) of the `ocre` command in both modes
- In the simulators of NuttX and Zephyr, their [system tests](SystemTests.md) and [end-to-end tests](EndToEndTests.md)

A line counts as executed if it was executed on one of the systems. The tests of the OCI image, in QEMU and on the real boards are not in the report. What only they execute looks as if it had no test.

Ocre needs other compile options for this, so the tests have their own builds. They use `gcov`, which is part of `gcc`, [gcovr](https://gcovr.com) and `jq`. All of them are in the [Devcontainers](../../building/Devcontainers.md). They do not use clang as the other tests on Linux do: its report only has one version of each function, but a function can be different on each system.

## Linux

Create a build directory and navigate to it:

```sh
mkdir tests/coverage/build
cd tests/coverage/build
```

Configure the cmake project. Note that `..` points to `tests/coverage`:

```sh
cmake ..
```

To build, run the tests and generate a report with only these tests:

```sh
make
```

If the command was successful, the coverage report is inside `coverage` in the `build` directory. Open `coverage/index.html`. `coverage/summary.md` has the numbers of each file.

You can run `make` again in the same directory. It only uses the data of the last run.

`make coverage.json` runs the same tests, but only collects the data for the [report with the other systems](#one-report).

## NuttX and Zephyr

Set `OCRE_TEST_COVERAGE=1` to build the tests for the simulator. They then need more time and more memory. For NuttX, from the root of the repository:

```sh
export OCRE_TEST_COVERAGE=1
tests/system/nuttx/run_suites.sh sim
tests/coverage/report.sh collect nuttx.json build/sim build/sim-cli
```

For Zephyr, in the directory of the workspace, and with its Python environment:

```sh
export OCRE_TEST_COVERAGE=1
ocre-runtime/tests/system/zephyr/run_suites.sh native_sim/native/64 lib ocre unit context container input_output shell vfs
ocre-runtime/tests/coverage/report.sh collect zephyr-suites.json build/*
ocre-runtime/tests/system/cli/build.sh native_sim/native/64
ocre-runtime/tests/system/cli/test_cli.py firmware build
ocre-runtime/tests/coverage/report.sh collect zephyr-cli.json build
```

A program only writes its data when it ends. So with the coverage, the end-to-end tests ask the simulator to end, and do not stop it like a power failure. The [tests of the firmware for the users](EndToEndTests.md#the-firmware-for-the-users) still do that.

## One report

`report.sh report` puts the data of several builds and systems together. The first argument is the directory for the report. The others are the files that the steps before have created. For Linux, this is the one of `make coverage.json`. The ones of Zephyr are in the directory of the workspace. From the root of the repository:

```sh
tests/coverage/report.sh report coverage tests/coverage/build/coverage.json nuttx.json ../zephyr-suites.json ../zephyr-cli.json
```

It needs the sources in the same version as the tests.

## All functions need a test

CI fails if there is a function that no test executes on any of the systems. The last step of the job `Coverage / Report` shows the names of these functions. To check it on your computer, with the same files as for the report:

```sh
tests/coverage/report.sh check tests/coverage/build/coverage.json nuttx.json ../zephyr-suites.json ../zephyr-cli.json
```

If a function has several versions with `#ifdef`, for example for NuttX and for Zephyr, each one needs a test.

Add a test for each of them, or remove the function if nothing uses it. With the data of only some of the systems, it knows only the functions that these build, and it can fail for one that is only tested on another system. There is no limit for the lines and the branches.

## What is not in the report

- `src/uthash`, `src/core_json` and `src/miniz`, because they are not ours
- What none of these builds compiles: the code that only a real board or QEMU needs
- The part of the `firmware` sample that is for NuttX. Its other files are in the report
