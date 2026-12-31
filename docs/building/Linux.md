<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building for Linux

This page is for those who want to build Ocre for Linux from its source code. It explains which tools you need, how to build and run the library, the samples and the programs, and all the [options of the build](#build-options). To only use Ocre, [install a package](../using/Packages.md), or run [Ocre in Docker or Podman](../using/OciImage.md).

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

The programs of the containers are compiled with the [WASI SDK](https://github.com/WebAssembly/wasi-sdk/releases), also the ones of `ocre-sdk` that the `demo` sample and the tests use. The library and the programs do not need it.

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

## Build options

### Build-time variables

Give them to `cmake` with `-D`, for example `cmake .. -DOCRE_CONTAINER_LOG_SIZE=65536`:

- `OCRE_CONTAINER_LOG_SIZE`: Maximum size in bytes of the [logs](../using/cli/ocre.md#ocre-container-logs) of each container, in the daemon and daemonless programs. The library alone has no logs. The default is 1048576 (1 MB). With 0, there are no logs.
- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `OCRE_KEEP_CONTAINERS`: With `ON`, the Ocre Library [keeps the containers](application/CustomLinuxApplication.md#containers-after-a-restart-of-your-application) of your application in the working directory. The programs do not need this.
- `OCRE_MAN_DIR`: Directory with the [manual pages](../contributing/RenderDocs.md#manual-pages), made by `docs/build_man.sh`. Only with `OCRE_SYSTEM_PATHS`. Without it, the programs are installed without manual pages.
- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images (`.tar`) to be added to the state information directory.
- `OCRE_SBOM`: With `ON`, the target `sbom` lists everything that is in the programs, and their licenses. Check [SBOM and licenses](../contributing/Sbom.md).
- `OCRE_SDK_PRELOADED_IMAGES`: List of examples of the ocre-sdk submodule, such as `hello-world`. The build makes an image of each one, with the same name, and adds it to the state information directory.
- `OCRE_SYSTEM_PATHS`: With `ON`, the programs do not use the build directory by default. The daemon uses `/var/lib/ocre` and `/run/ocre`, and daemonless a directory in the home of each user. This is for the [packages](../using/Packages.md), which are only available with it.

### Images

By default, the build does not include any images, and needs neither the `ocre-sdk` submodule nor the WASI SDK. The [mini sample](samples/mini.md) has its image in the program. The [demo sample](samples/demo.md) is only built on request, with `make ocre_demo`, which also builds its images.

To add other images to the state information directory, for example for testing, use the variables above:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;filesystem"
make
```

The script [`ocre-image`](../containers/BuildingImages.md#with-ocre-image) of the `ocre-sdk` submodule writes them there, with its option [`--output-storage`](../using/cli/ocre-image.md#ocre-image-build). It writes the same files as `ocre load`. A `.wasm` file in `OCRE_PRELOADED_IMAGES` is an error, and the message has the command to convert it.

### Other options

The other options, such as limits, are in the file `src/platform/posix/include/ocre/platform/config.h`. Do not change them, and use the defaults.

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](../contributing/Versioning.md) explains where they come from, and how a program reads them.

## State information directory

In Linux, the [state information](../how-it-works/StateInformation.md) is stored by default in `src/ocre/var/lib/ocre`, relative to the current directory. If the build includes images, it puts them there, inside the build directory.

Whenever an Ocre context is created, this working directory is created if it does not exist, and used as the state information directory.

## How the build works

Ocre is built with CMake. The `CMakeLists.txt` in the root of the repository builds the library, the samples and the programs. The [system tests](../contributing/tests/SystemTests.md), the [leak checks](../contributing/tests/LeakChecks.md) and the [coverage](../contributing/tests/CoverageReports.md) have their own ones, because they need other options. The options above are for the first one. The system tests and the leak checks include it, so they have them too.

These directories have a `CMakeLists.txt` to start with:

- `/`: Main Ocre Library and samples
- `/tests/system/posix`: POSIX System Tests
- `/tests/system/posix-ipc`: System Tests of the daemon
- `/tests/system/posix-daemonless`: System Tests of the daemonless program
- `/tests/unit`: Unit Tests
- `/tests/leaks`: Memory Leak Checks
- `/tests/coverage`: Source code coverage generation

This page describes the first one. The [beginning](#building-for-linux) of this page has links to the pages of the others.

## Your own application

To run containers from your own program, [add Ocre to it](application/CustomLinuxApplication.md).
