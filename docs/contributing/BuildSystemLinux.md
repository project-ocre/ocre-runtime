<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Linux build system

This page is for those who change Ocre, or who build it with other options than the default ones. It describes the build of Ocre for Linux, and its options. For the first steps, check [Building for Linux](../building/Linux.md). The same page for the other systems is the one for [NuttX](BuildSystemNuttx.md) and for [Zephyr](BuildSystemZephyr.md).

Ocre is built with CMake. The `CMakeLists.txt` in the root of the repository builds the library, the samples and the programs. The [system tests](tests/SystemTests.md), the [leak checks](tests/LeakChecks.md) and the [coverage](tests/CoverageReports.md) have their own ones, because they need other options. This page describes what all of them have in common.

## Configuration

This section describes the build-time configuration honored by samples and tests in Linux.

### Version

The version of Ocre and its commit ID are compiled into the library. [Versioning](Versioning.md) explains where they come from, and how a program reads them.

### Build configuration

The default Ocre build configuration is in the file `src/platform/posix/include/ocre/platform/config.h`.
These options should not be changed by the user and the defaults should be used.

### build-time variables

Some relevant build-time variables are described below:

- `OCRE_CONTAINER_LOG_SIZE`: Maximum size in bytes of the [logs](../using/cli/ocre.md#ocre-container-logs) of each container, in the daemon and daemonless programs. The library alone has no logs. The default is 1048576 (1 MB). With 0, there are no logs.
- `OCRE_INPUT_FILE`: Absolute path of the image (`.tar`) that the mini sample runs.
- `OCRE_KEEP_CONTAINERS`: With `ON`, the Ocre Library [keeps the containers](../building/application/CustomLinuxApplication.md#containers-after-a-restart-of-your-application) of your application in the working directory. The programs do not need this.
- `OCRE_MAN_DIR`: Directory with the [manual pages](RenderDocs.md#manual-pages), made by `docs/build_man.sh`. Only with `OCRE_SYSTEM_PATHS`. Without it, the programs are installed without manual pages.
- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images (`.tar`) to be added to the state information directory.
- `OCRE_SBOM`: With `ON`, the target `sbom` lists everything that is in the programs, and their licenses. Check [SBOM and licenses](Sbom.md).
- `OCRE_SDK_PRELOADED_IMAGES`: List of examples of the ocre-sdk submodule, such as `hello-world`. The build makes an image of each one, with the same name, and adds it to the state information directory.
- `OCRE_SYSTEM_PATHS`: With `ON`, the programs do not use the build directory by default. The daemon uses `/var/lib/ocre` and `/run/ocre`, and daemonless a directory in the home of each user. This is for the [packages](../using/Packages.md), which are only available with it.

### Images

By default, the build does not include any images, and needs neither the `ocre-sdk` submodule nor the WASI SDK. The [mini sample](../building/samples/mini.md) has its image in the program. The [demo sample](../building/samples/demo.md) is only built on request, with `make ocre_demo`, which also builds its images.

To add other images to the state information directory, for example for testing, use the variables above:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;filesystem"
make
```

The script [`ocre-image`](../containers/BuildingImages.md#with-ocre-image) of the `ocre-sdk` submodule writes them there, with its option [`--output-storage`](../using/cli/ocre-image.md#ocre-image-build). It writes the same files as `ocre load`. A `.wasm` file in `OCRE_PRELOADED_IMAGES` is an error, and the message has the command to convert it.

### State information directory

In Linux, the [state information](../how-it-works/StateInformation.md) is stored by default in `src/ocre/var/lib/ocre`, relative to the current directory. If the build includes images, it puts them there, inside the build directory.

Whenever an Ocre context is created, this working directory is created if it does not exist, and used as the state information directory.
