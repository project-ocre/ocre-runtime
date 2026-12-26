<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Get Started with Linux

This page is for those who want to build Ocre for Linux from its source code. It explains which tools you need, and how to build and run the library, the samples and the programs. To only use Ocre, [install a package](Packages.md), or use the [OCI image](OciImage.md) with Docker or Podman.

The samples we currently provide for Linux are the following. Check their specific instruction for
detailed explanation for each sample:

- [`src/samples/mini/posix`](samples/mini.md)
- [`src/samples/demo/posix`](samples/demo.md)
- [`src/samples/custom-runtime/posix`](CustomRuntime.md#the-sample)

To manage containers from the command line, there are these programs:

- [`src/programs/daemon`](programs/daemon.md): the `ocred` daemon, and the `ocre` command line that controls it
- [`src/programs/daemonless`](programs/daemonless.md): the `ocre` command line, without a daemon

We also provide tests. Please refer to their specific instructions for detailed explanation:

- [`tests/system`: System tests](tests/SystemTests.md)
- [`tests/unit`: Unit tests](tests/UnitTests.md)
- [`tests/leaks`: Memory leak checks](tests/LeakChecks.md)
- [`tests/packages`: Tests of the packages and of the OCI image](tests/PackageTests.md)

To look for bugs without running the code, there is also a [static analysis](tests/StaticAnalysis.md).

We can also generate source code coverage reports:

- [`tests/coverage`: Source code coverage reports](tests/CoverageReports.md)

## Set up instructions

### Devcontainer

The devcontainer can be built and started in VS Code (using the devcontainer extension) or using the devcontainer-cli and requires a working docker environment. Please refer to the [devcontainer section](Devcontainers.md) for information on how to set up the devcontainer.

### Native host development setup

If you prefer to use native builds, you need:

- Linux distribution: Ubuntu 24.04 is recommended.
- Git 2.43 or higher
- CMake 3.20.0 or higher
- A C99 compatible compiler (GCC or Clang recommended)

To run the leak checks, `clang` is required, with its sanitizers (`libclang-rt-dev`), and for the automatic formatting, `clang-format`.

Install everything in Ubuntu 24.04 with:

```sh
sudo apt install git cmake build-essential clang libclang-rt-dev clang-format libcurl4-openssl-dev
```

The images of `ocre-sdk`, such as the ones of the `demo` sample, are built with the [WASI SDK](NativeBuild.md#wasi-sdk). If it is not in `/opt/wasi-sdk`, their build downloads it.

## General instructions

The build system is based on cmake. There are several "entry points" to the build system:

- `/`: Main Ocre Library and samples
- `/tests/system/posix`: POSIX System Tests
- `/tests/system/posix-ipc`: System Tests of the daemon
- `/tests/system/posix-daemonless`: System Tests of the daemonless program
- `/tests/unit`: Unit Tests
- `/tests/leaks`: Memory Leak Checks
- `/tests/coverage`: Source code coverage generation

The building of Ocre with the main entry point `/` is described below. The building of the other entry points is described on each of their documentation pages, linked above.

## Main Ocre Library and samples

This will build the main ocre library, the programs for Linux, and the `mini` and `custom-runtime` samples. There are no container images in this build.

Go to the root of this repository. If you did not clone it with `--recurse-submodules`, get the submodules first:

```sh
git submodule update --init --recursive
```

Then build:

```sh
mkdir build
cd build
cmake ..
make
```

If you need to build the library in debug mode, pass the argument `-DCMAKE_BUILD_TYPE=Debug` to
`cmake ..` command above.

To run the `mini` sample, from the `build` directory, execute:

```sh
./src/samples/mini/posix/ocre_mini
```

For more information about the `mini` sample, refer to the [mini sample documentation](samples/mini.md).

To build the `demo` sample with its images, and run it, from the `build` directory, execute:

```sh
make ocre_demo
./src/samples/demo/posix/ocre_demo
```

The working directory should be the `build` directory. `ocre_demo` requires the state information files in
`./src/ocre/var/lib/ocre`.

For more information about the `demo` sample, refer to the [demo sample documentation](samples/demo.md).

To run a container from the command line, download its image first with `ocre pull`, or use one of the images of the demo, which are there after `make ocre_demo`. From the `build` directory, execute:

```sh
./src/programs/daemonless/ocre run hello-world.wasm
```

For more information about the `ocre` command, refer to the [Ocre CLI](cli/commands.md) documentation.
