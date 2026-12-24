<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Tests

This document helps you to choose which tests to run for a change, and explains what CI runs.

## Which test for which change

| Tests | Directory | What they test | More information |
|-------|-----------|----------------|------------------|
| Unit | `tests/unit` | One component at a time, with fakes around it | [Unit Tests](UnitTests.md) |
| System, Linux | `tests/system/posix` | The Ocre Library with real containers | [System Tests](SystemTests.md#linux) |
| System, daemon | `tests/system/posix-ipc` | The daemon, its client library and command line | [System Tests](SystemTests.md#daemon-and-client) |
| System, daemonless | `tests/system/posix-daemonless` | The command line that runs the containers without a daemon | [System Tests](SystemTests.md#daemonless) |
| System, Zephyr | `tests/system/zephyr` | The Ocre Library on `native_sim` and in QEMU | [System Tests](SystemTests.md#zephyr) |
| Leaks | `tests/leaks` | Memory leaks and errors, in the samples and system tests of the library | [Leak checks](LeakChecks.md) |
| Coverage | `tests/coverage` | Which lines of the code the tests execute | [Coverage reports](CoverageReports.md) |
| Hardware | `tests_hw` | A real board. Disabled in CI at the moment | [tests_hw](../../tests_hw/README.md) |

Start with the quickest one that covers your change:

| Changed files | Run at least |
|---------------|--------------|
| `src/ocre`, `src/common` | Unit, system on Linux, leaks |
| `src/runtime`, `wasm-micro-runtime` | System on Linux and Zephyr, leaks |
| `src/platform/posix` | Unit, system on Linux |
| `src/platform/zephyr`, `zephyr` | System on Zephyr, for both `native_sim` and QEMU |
| `src/shell`, `src/ipc`, `src/programs/daemon` | Unit, system of the daemon and daemonless |
| `src/programs/common` | System of the daemon and daemonless |
| `src/programs/daemonless` | System of daemonless |
| Comments in the public headers | [Render the documentation](../RenderDocs.md) |
| `docs`, or any `.md` file | [Formatting](#formatting-and-licenses), and [render the documentation](../RenderDocs.md) |

## Tools

The easiest way is to use the [Devcontainers](../Devcontainers.md). They are built from the same files as the ones of CI, so the results are the same.

Without them, on Ubuntu 24.04, these packages are needed for the tests on Linux:

```sh
sudo apt install git python3 build-essential cmake clang libclang-rt-dev llvm libcurl4-openssl-dev
```

The [WASI SDK](https://github.com/WebAssembly/wasi-sdk) must be in `/opt/wasi-sdk`, for all but the unit tests, because the containers of the tests are built from their source. Check [how to install it](../NativeBuild.md#wasi-sdk).

These packages are needed for the formatting checks:

```sh
sudo apt install clang-format yamllint python3-autopep8 markdownlint
```

Other versions of these tools can format the files in a different way, and then CI fails. The ones of Ubuntu 24.04 are the reference.

For Zephyr, check [Get Started with Zephyr](../GetStartedZephyr.md).

Remember to get the submodules first:

```sh
git submodule update --init --recursive
```

## Before a pull request

Run these commands from the root of the repository. The build directories are ignored by Git:

```sh
# Unit tests
cmake -S tests/unit -B build/unit
make -C build/unit -j run-unittests

# System tests of the library
cmake -S tests/system/posix -B build/posix
make -C build/posix
make -C build/posix run-systests
```

For the daemon, do the same with `tests/system/posix-ipc`, and for daemonless with `tests/system/posix-daemonless`. For all the system tests, add `-DSANITIZER=ON` to the first command to also look for memory errors.

If a test fails, its output is printed. Check the [system tests](SystemTests.md#build-and-run) for the files with the logs.

## Formatting and licenses

Run the scripts from the root of the repository. All but the first one also use the files of the `src/ipc/zcbor` submodule, and fail there. CI runs them without the submodules. To do the same, commit your changes and use a new worktree:

```sh
git worktree add --detach ../ocre-format
cd ../ocre-format
```

These are the scripts:

| Script | Checks | Fixes the files |
|--------|--------|-----------------|
| `scripts/check_c_formatting.sh` | C files, with `clang-format` | With `-f` |
| `scripts/check_py_formatting.sh` | Python files, with `autopep8` | With `-f` |
| `scripts/yml_linter.sh` | YAML files, with `yamllint` | No |
| `scripts/md_linter.sh` | Markdown files, with `mdl` | No |
| `scripts/check_license_banner_c.sh` | License at the top of the C files | No |
| `scripts/check_license_banner_conf_files.sh` | License at the top of the scripts and configuration files | No |
| `scripts/check_license_banner_md.sh` | License at the top of the Markdown files | No |

For example, to format the C code:

```sh
sh scripts/check_c_formatting.sh -f
```

For a new file, copy the license from another file of the same type.

## What CI runs

CI runs for each pull request and for each commit in `main`. The first step builds the Devcontainers again if their files changed, because the others run inside them. Everything is in `.github/workflows`:

| Workflow | What it does |
|----------|--------------|
| `formatting-checks.yml` | All the scripts of the table above |
| `docs.yml` | [Renders the documentation](../RenderDocs.md). It does not use the Devcontainers |
| `linux.yml` | Unit tests, system tests of the library, of the daemon and of daemonless (the last two also with the sanitizer), leaks and coverage. Then builds Ocre, and runs the `mini`, `custom-runtime` and `demo` samples |
| `zephyr.yml` | Builds the `mini`, `demo` and `firmware` samples for `native_sim/native/64`, `b_u585i_iot02a` and `pico_plus2/rp2350b/m33_0`. Runs `mini` and `demo` on `native_sim/native/64` |
| `zephyr-systests.yml` | System tests on `native_sim/native/64` and on `mps2/an521/cpu0`, in QEMU |

All the steps of `linux.yml` are in one job, so the first failure hides the results of the next steps.

The results are in the page of the run, in GitHub:

- The log of each step has the output of the tests that failed.
- The `ocre-coverage` artifact is the coverage report, in HTML. The summary is also written as a comment in the pull request, if its branch is in the main repository and not in a fork.
- The `ocre-docs` artifact is the rendered documentation.
- The `ocre-zephyr-*` artifacts are the firmware of the samples.

No test runs on real hardware, because the runner for the `b_u585i_iot02a` board is offline. If your change depends on hardware, tell in the pull request on which board you tested it.

## Add a test

- For the behavior of one function, or for errors that are hard to cause, add a [unit test](UnitTests.md#adding-a-test).
- For the API of the library, add a case to `lib.c`, `ocre.c`, `context.c`, `container.c` or `input_output.c` in `tests/system`. The same file is used on Linux and on Zephyr, and the last three also with the daemon and daemonless.
- For something specific to the daemon or its command line, add a case to `tests/system/posix-ipc/ocred.c`. For daemonless, the file is `tests/system/posix-daemonless/daemonless.c`.

The tests use [Unity](https://github.com/ThrowTheSwitch/Unity). A new case is a function, and a line with `RUN_TEST()` in the `main()` of the same file.

The images for the tests are in the `testing` directory of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk). A very small program can be in `tests/system/apps` instead. It is embedded in the test as a C header. Check [how to add one](SystemTests.md#programs-for-the-containers).
