<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for Linux

This page is for those who want to build Ocre for Linux from its source code. It explains which tools you need, and how to build and run the library, the samples and the programs. To only use Ocre, [install a package](../using/Packages.md), or run [Ocre in Docker or Podman](../using/OciImage.md).

The same page for the other systems is the one for [NuttX](Nuttx.md) and for [Zephyr](Zephyr.md).

The samples we currently provide for Linux are the following. Check their specific instruction for
detailed explanation for each sample:

- [`src/samples/mini/posix`](samples/mini.md)
- [`src/samples/demo/posix`](samples/demo.md)
- [`src/samples/custom-runtime/posix`](application/CustomRuntime.md#the-sample)

To manage containers from the command line, there are these programs:

- [`src/programs/daemon`](../using/modes/daemon.md): the `ocred` daemon, and the `ocre` command line that controls it
- [`src/programs/daemonless`](../using/modes/daemonless.md): the `ocre` command line, without a daemon

We also provide tests. Please refer to their specific instructions for detailed explanation:

- [`tests/system`: System tests](../contributing/tests/SystemTests.md), and the [end-to-end tests](../contributing/tests/EndToEndTests.md)
- [`tests/unit`: Unit tests](../contributing/tests/UnitTests.md)
- [`tests/leaks`: Memory leak checks](../contributing/tests/LeakChecks.md)
- [`tests/packages`: Tests of the packages and of the OCI image](../contributing/tests/PackageTests.md)

To look for bugs without running the code, there is also a [static analysis](../contributing/tests/StaticAnalysis.md).

We can also generate source code coverage reports:

- [`tests/coverage`: Source code coverage reports](../contributing/tests/CoverageReports.md)

## Tools

### Devcontainer

The `linux` [devcontainer](Devcontainers.md) has all of them. Without it, install them as in the next section.

### Tools for Ubuntu

Without the Devcontainer, you need:

- Linux distribution: Ubuntu 24.04 LTS is recommended, and is our reference system. The instructions can be easily adapted for other Linux distributions, as well as other POSIX based operating systems.
- Git 2.43 or higher
- CMake 3.20.0 or higher
- Python 3.12 or higher, which is the oldest version that Ocre supports. It is needed to build [images](../containers/BuildingImages.md), to add them to a build, and for the [SBOM](../contributing/Sbom.md), the tests and the [documentation](../contributing/RenderDocs.md). The programs of Ocre do not need it.
- A C99 compatible compiler (GCC or Clang recommended)

To run the leak checks, `clang` is required, with its sanitizers (`libclang-rt-dev`), and for the automatic formatting, `clang-format`.

Install everything in Ubuntu 24.04 with:

```sh
sudo apt install git cmake python3 build-essential clang libclang-rt-dev clang-format libcurl4-openssl-dev libssl-dev curl
```

### WASI SDK

The containers are built with the [WASI SDK](https://github.com/WebAssembly/wasi-sdk/releases), also the ones of `ocre-sdk` that the `demo` sample and the tests use. The library and the programs do not need it.

The recommended version is `wasi-sdk-29`, and its usual place is `/opt/wasi-sdk`. There, it is found without any environment variable. If it is not there, and `WASI_SDK_PATH` is not set, the build of the images of `ocre-sdk` downloads this version to a directory of its own.

Install it on x86-64 or 64-bit Arm:

```sh
sudo mkdir -p /opt/wasi-sdk && \
    curl -sSL https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-29/wasi-sdk-29.0-$(uname -m | sed s/aarch64/arm64/)-linux.tar.gz | \
        sudo tar zxvf - --strip-components=1 -C /opt/wasi-sdk
```

Check that it works:

```sh
/opt/wasi-sdk/bin/clang --version
```

The output should be similar to:

```
clang version 21.1.4-wasi-sdk (https://github.com/llvm/llvm-project 222fc11f2b8f25f6a0f4976272ef1bb7bf49521d)
Target: wasm32-unknown-wasi
Thread model: posix
InstalledDir: /opt/wasi-sdk/bin
Configuration file: /opt/wasi-sdk/bin/clang.cfg
```

## Get the sources

Get the repository, with its submodules, and go to its root:

```sh
git clone --recurse-submodules https://github.com/project-ocre/ocre-runtime.git
cd ocre-runtime
```

If you already have it, but without the submodules, get them with:

```sh
git submodule update --init --recursive
```

## Build and run

This builds the main Ocre Library, the programs for Linux, and the `mini` and `custom-runtime` samples. There are no container images in this build:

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

To run a container from the command line, use the name of its image in a registry, or one of the images of the demo, which are there after `make ocre_demo`. From the `build` directory, execute:

```sh
./src/programs/daemonless/ocre run hello-world
```

For another image, [load its file](../using/Images.md#load-an-image-from-a-file) first, with the same program and also from the `build` directory:

```sh
./src/programs/daemonless/ocre load -t hello:1.0 /path/to/hello.tar
./src/programs/daemonless/ocre run hello:1.0
```

The page of [`ocre`](../using/cli/ocre.md) has all the commands.

### Other entry points

The build system is based on cmake. There are several "entry points" to the build system:

- `/`: Main Ocre Library and samples
- `/tests/system/posix`: POSIX System Tests
- `/tests/system/posix-ipc`: System Tests of the daemon
- `/tests/system/posix-daemonless`: System Tests of the daemonless program
- `/tests/unit`: Unit Tests
- `/tests/leaks`: Memory Leak Checks
- `/tests/coverage`: Source code coverage generation

The building of Ocre with the main entry point `/` is described above. The building of the other entry points is described on each of their documentation pages, linked at the beginning of this page.

The page of the [Linux build system](../contributing/BuildSystemLinux.md) has the options of the build.

## Your own application

To run containers from your own program, [add Ocre to it](application/CustomLinuxApplication.md).
