<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Source code test coverage reports

This page is for everybody who changes Ocre. It shows how to find out which lines of the code the tests execute.

The coverage reports use the coverage mapping of clang.
They build an instrumented version of Ocre, and run the [System Tests](SystemTests.md#linux) of the library, of the daemon and of daemonless, and the [Unit Tests](UnitTests.md) with it.

Currently, these only run on Linux.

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
