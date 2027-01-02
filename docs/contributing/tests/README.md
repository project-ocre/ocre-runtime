<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Test overview

This page is for everybody who changes Ocre. It helps you to choose which tests to run for a change, shows how to run them, and explains what CI runs.

In short, before a pull request:

1. Find your change in the second table of [Which test for which change](#which-test-for-which-change).
2. Run the commands of [Before a pull request](#before-a-pull-request), and the other tests that the table names.
3. Run the checks of [Formatting and licenses](#formatting-and-licenses).

## Three levels

| Level | What it tests | How |
|-------|---------------|-----|
| [Unit](UnitTests.md) | One component | It calls the functions of the component, with fakes around it |
| [System, of the library](SystemTests.md) | The Ocre Library with real containers, on Linux, NuttX and Zephyr | It calls the functions of the API |
| [End-to-end](EndToEndTests.md) | The finished programs, the firmware, the packages, and the OCI image | It types commands in a terminal, as a user does, and calls no code of Ocre |

The system tests of the daemon and of daemonless are between the last two: they use the API, and also start the programs. There, `make run-systests` also runs the end-to-end tests.

## Which test for which change

| Tests | Directory | What they test | More information |
|-------|-----------|----------------|------------------|
| Unit | `tests/unit` | One component at a time, with fakes around it. On Linux, [NuttX and Zephyr](UnitTests.md#nuttx-and-zephyr) | [Unit tests](UnitTests.md) |
| System, Linux | `tests/system/posix` | The Ocre Library with real containers | [System tests](SystemTests.md#linux) |
| System, daemon | `tests/system/posix-ipc` | The daemon, its client library and command line | [System tests](SystemTests.md#daemon-and-client) |
| System, daemonless | `tests/system/posix-daemonless` | The command line that runs the containers without a daemon | [System tests](SystemTests.md#daemonless) |
| System, NuttX | `tests/system/nuttx` | The Ocre Library, `ocred` and `ocre` in the simulator of NuttX and in QEMU | [System tests](SystemTests.md#nuttx) |
| System, Zephyr | `tests/system/zephyr` | The Ocre Library on `native_sim` and in QEMU | [System tests](SystemTests.md#zephyr) |
| End-to-end | `tests/system/cli` | The finished programs and the firmware, used with the `ocre` command as a user does. The same test for the daemon, daemonless, and the firmware for NuttX and Zephyr | [End-to-end tests](EndToEndTests.md) |
| Leaks | `tests/leaks` | Memory leaks and errors, in the samples and system tests of the library | [Leak checks](LeakChecks.md) |
| Coverage | `tests/coverage` | Which lines of the code the tests execute | [Coverage reports](CoverageReports.md) |
| Packages | `tests/packages` | The packages for the distributions of Linux, and the OCI image, installed and used as a user does. These are also end-to-end tests | [Package tests](PackageTests.md) |
| Release | `tests/release` | The scripts for a release and for the images of the Devcontainers, without GitHub | [Release procedure](../Release.md#test-the-scripts) |
| Options | `tests/kconfig` | That the options of Ocre for NuttX and for Zephyr are the same, with the same text, except for what has a reason | [Options of NuttX and Zephyr](../../how-it-works/Platform.md#options-of-nuttx-and-zephyr) |
| Parallel tests | `tests/test_parallel.py` | `tests/parallel.py`, which runs the tests of the command line and of the packages in several parts at the same time | [Several tests at the same time](EndToEndTests.md#several-tests-at-the-same-time) |
| SBOM | `tests/sbom` | The scripts that list what is in the programs, and check the licenses | [SBOM and licenses](../Sbom.md#tests) |
| Documentation | `tests/docs` | The scripts that take the [text for one of the readers](../RenderDocs.md#text-for-some-readers), and the [pages of the Ocre SDK](../RenderDocs.md#pages-of-the-ocre-sdk) | [Render the documentation](../RenderDocs.md) |
| Static analysis | `src` | Looks for bugs in the C code for Linux, without running it | [Static analysis](StaticAnalysis.md) |
| Hardware | `tests_hw` | A real board. Disabled in CI at the moment | [tests_hw](../../../tests_hw/README.md) |

Start with the quickest one that covers your change:

| Changed files | Run at least |
|---------------|--------------|
| `src/ocre`, `src/common` | Unit, and the suite `unit` on NuttX or Zephyr, system on Linux, leaks |
| `src/runtime`, `wasm-micro-runtime` | System on Linux, NuttX and Zephyr, leaks |
| `src/platform/posix` | Unit, system on Linux |
| `src/platform/nuttx`, `nuttx`, or a file of `src/platform/posix` that NuttX uses | System on NuttX, for both `sim` and QEMU |
| `src/platform/zephyr`, `zephyr` | System on Zephyr, for both `native_sim` and QEMU |
| `src/programs/nuttx` | System on NuttX, for both `sim` and QEMU |
| `src/programs/zephyr` | System (`shell`) and end-to-end on Zephyr |
| `src/shell`, `docs/using/cli` | Unit, end-to-end for all the targets, and the [manual pages](../RenderDocs.md#manual-pages) |
| `src/platform/linux` | Unit, and end-to-end with the [pins of the kernel](EndToEndTests.md#pins-on-linux) |
| `src/vfs`, `src/platform/nuttx/gpio.c`, `src/platform/zephyr/gpio.c` | Unit, system on all the systems, end-to-end on NuttX |
| `docs/using/vfs`, and the other pages about virtual files | System and end-to-end on Linux, for the [examples](SystemTests.md#examples-of-the-documentation) and the options of the drivers, and the [manual pages](../RenderDocs.md#manual-pages) |
| `src/ipc`, `src/programs/daemon/client` | Unit, system of the daemon and daemonless, end-to-end on NuttX and Zephyr |
| `src/programs/daemon/ocred` | Unit, system of the daemon and daemonless |
| `src/programs/monolithic`, `src/programs/common/execute.c` | Unit, system (`client_context`, `client_container` and `client_input_output` on NuttX, `shell` on Zephyr), end-to-end on NuttX and Zephyr |
| The rest of `src/programs/common` | Unit, system of the daemon and daemonless |
| `src/programs/daemonless` | System of daemonless |
| `packages`, `cmake/install.cmake`, `cmake/packages.cmake` | Packages, and the OCI image |
| `scripts/*release*`, `scripts/source_archive.sh`, `scripts/ci_files.py`, `scripts/firmware_archives.py`, `scripts/devcontainer_*.sh` | Release |
| `.github/workflows/main.yml` | `python3 tests/workflows/test_main.py`, for the [list of the required jobs](../GithubWorkflows.md#the-required-check) |
| `scripts/sbom`, `cmake/sbom.cmake` | SBOM, and create the [SBOM](../Sbom.md) of the programs and of a firmware |
| Comments in the public headers | [Render the documentation](../RenderDocs.md) |
| Comments in the other headers | [Render the internal functions](../RenderDocs.md#internal-functions) |
| A new sample in `src/samples`, or another version of `ocre-sdk` | [Render the documentation](../RenderDocs.md#samples), which checks that each sample has a page |
| `docs/guards.py`, `docs/sdk.py` | Documentation |
| `docs/conf.py`, `docs/build_man.sh` | [Render the documentation](../RenderDocs.md) and the [manual pages](../RenderDocs.md#manual-pages), and Packages |
| `docs`, or any `.md` file | [Formatting](#formatting-and-licenses), and [render the documentation](../RenderDocs.md) |

## Tools

The easiest way is to use the [Devcontainers](../../building/Devcontainers.md). They are built from the same files as the ones of CI, so the results are the same.

The scripts need Python 3.12 or newer.

Without the Devcontainers, on Ubuntu 24.04, these packages are needed for the tests on Linux:

```sh
sudo apt install git python3 build-essential cmake clang libclang-rt-dev llvm libcurl4-openssl-dev libssl-dev openssl
```

The [WASI SDK](https://github.com/WebAssembly/wasi-sdk) must be in `/opt/wasi-sdk`, for all but the unit tests, because the containers of the tests are built from their source. Check [how to install it](../../building/Linux.md#wasi-sdk).

These packages are needed to check the format:

```sh
sudo apt install clang-format yamllint python3-autopep8 markdownlint
```

And these ones for the [static analysis](StaticAnalysis.md):

```sh
sudo apt install cppcheck clang-tidy jq
```

Other versions of these tools can format the files in a different way, or find other problems, and then CI fails. The ones of Ubuntu 24.04 are the reference.

For the tests on the other systems, check the tools of [NuttX](../../building/Nuttx.md#tools) and of [Zephyr](../../building/Zephyr.md#tools).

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

# Static analysis
sh scripts/check_static_analysis.sh
```

For the daemon, do the same with `tests/system/posix-ipc`, and for daemonless with `tests/system/posix-daemonless`. Use another build directory for each one. Add a [sanitizer](#sanitizers) to find more errors.

Then run the other tests that [the table](#which-test-for-which-change) names for your change, and the checks of [Formatting and licenses](#formatting-and-licenses).

If a test fails, its output is printed. Check the [system tests](SystemTests.md#build-and-run) for the files with the logs.

## Sanitizers

They are options of the compiler, which look for errors while the tests run. Add one of them to the first `cmake` command:

| Option | Finds |
|--------|-------|
| `-DSANITIZER=ON` | Memory errors, leaks and undefined behavior. The unit tests always have it |
| `-DSANITIZER=thread` | Data races: two threads use the same memory at the same time, without a lock. For the unit tests, and the system tests of the library |

An error in any process fails the test, also in the processes of the containers, in their supervisors and in the ones of the daemon. In the system tests, the reports are in the file [`test_*.sanitizer`](SystemTests.md#build-and-run).

The runtime engine is not checked for undefined behavior, because it is not our code.

## Formatting and licenses

Run these scripts from the root of the repository:

| Script | Checks | Fixes the files |
|--------|--------|-----------------|
| `scripts/check_c_formatting.sh` | C files, with `clang-format` | With `-f` |
| `scripts/check_py_formatting.sh` | Python files, with `autopep8`. | With `-f` |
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

If you add code or a library from another project, also check [its license](../Sbom.md#add-code-from-another-project).

## What CI runs

CI runs all of this for each pull request, except for the tests on real hardware. Check [GitHub workflows](../GithubWorkflows.md) for the details, and for where the results are.

## Add a test

- For the behavior of one function, or for errors that are hard to cause, add a [unit test](UnitTests.md#adding-a-test).
- For the API of the library, add a case to `lib.c`, `ocre.c`, `context.c`, `container.c` or `input_output.c` in `tests/system`. The same file is used on Linux, NuttX and Zephyr, and the last three also with the daemon and daemonless. For the virtual files, the file is `vfs.c`, also on all three.
- For a command, or for what the user sees, add a case to the [end-to-end tests](EndToEndTests.md#add-a-case), in `tests/system/cli/test_cli.py`. It runs for the daemon, for daemonless, and for the firmware with NuttX and with Zephyr. Every documented command and option needs one, or this test fails.
- For a new file with tests of the API, [add it on all the systems](SystemTests.md#add-a-test-program).
- For something specific to the daemon, add a case to `tests/system/posix-ipc/ocred.c`. For daemonless, the file is `tests/system/posix-daemonless/daemonless.c`.

**A new test runs on Linux, NuttX and Zephyr.** For all three kinds, each exception is in one list, with its reason, and CI fails if one is missing or not right anymore:

| Tests | The list |
|-------|----------|
| Unit | [`tests/unit/unit_tests.py`](UnitTests.md#exceptions) |
| System | [`tests/system/suites.py`](SystemTests.md#where-each-test-program-runs) |
| End-to-end | [`tests/system/cli/skips.py`](EndToEndTests.md#skipped-tests) |

The tests use [Unity](https://github.com/ThrowTheSwitch/Unity). A new case is a function, and a line with `RUN_TEST()` in the `main()` of the same file.

The images for the tests are in the `testing` directory of the [Ocre SDK](https://github.com/project-ocre/ocre-sdk). A very small program can be in `tests/system/apps` instead. It is embedded in the test as a C header. Check [how to add one](SystemTests.md#programs-for-the-containers).
