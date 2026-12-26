<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre Build System for Linux

This page is for those who change Ocre, or who build it with other options than the default ones. It describes the build of Ocre for Linux, and its options. For the first steps, check [Get Started with Linux](GetStartedLinux.md).

Ocre build system is based on CMake. This provides an easy way of embedding Ocre in different Linux applications,
as well as easy integration with other projects and generation of target executables.

Since Linux does support multiple applications, we need a single entry point for building the Ocre library and all the sample applications.

However, for [memory leak checks](tests/LeakChecks.md) and [source code test coverage report generation](tests/CoverageReports.md), it is necessary to build Ocre with a different set of build time options. While for [system tests](tests/SystemTests.md), we need to include Unity. Please check their documentation for more information.

This file describes the generic configuration that is used by Ocre Library or the builds described above.

## Configuration

This section describes the build-time configuration honored by samples and tests in Linux.

### Version

There are several components of the Ocre version that gets compiled in the project.

The file `src/common/version.h` includes the Ocre Library version string.
While the file `commit_id.h` includes the commit ID of the Ocre Library.
If this file is not present in the source tree, the file is generated during the build process and is stored in the build directory.
If the file does not exist, and the source tree is not a valid git repository, the build will fail.

Check [Versioning](Versioning.md) documentation for more information.

### Ocre build Configuration

The default Ocre build configuration is in the file `src/platform/posix/include/ocre/platform/config.h`.
These options should not be changed by the user and the defaults should be used.

### build-time variables

Some relevant build-time variables are described below:

- `OCRE_CONTAINER_LOG_SIZE`: Maximum size in bytes of the [logs](cli/commands.md#container-logs) of each container. The default is 1048576 (1 MB). With 0, there are no logs.
- `OCRE_INPUT_FILE`: Absolute path to the container file to be executed by the mini sample application.
- `OCRE_KEEP_CONTAINERS`: With `ON`, the Ocre Library [keeps the containers](EmbeddingOcre.md#containers-after-a-restart-of-your-application) of your application in the working directory. The programs do not need this.
- `OCRE_MAN_DIR`: Directory with the [manual pages](RenderDocs.md#manual-pages), made by `docs/build_man.sh`. Only with `OCRE_SYSTEM_PATHS`. Without it, the programs are installed without manual pages.
- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images to be added to the state information directory.
- `OCRE_SBOM`: With `ON`, the target `sbom` lists everything that is in the programs, and their licenses. Check [SBOM and licenses](Sbom.md).
- `OCRE_SDK_PRELOADED_IMAGES`: List of ocre-sdk submodule target images to be added to the state information directory.
- `OCRE_SYSTEM_PATHS`: With `ON`, the programs do not use the build directory by default. The daemon uses `/var/lib/ocre` and `/run/ocre`, and daemonless a directory in the home of each user. This is for the [packages](Packages.md), which are only available with it.

### Images

By default, the build does not include any images, and needs neither the `ocre-sdk` submodule nor the WASI SDK. The [mini sample](samples/mini.md) has its image in the program. The [demo sample](samples/demo.md) is only built on request, with `make ocre_demo`, which also builds its images.

To add other images to the state information directory, for example for testing, use the variables above:

```sh
cmake .. "-DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm;filesystem.wasm"
make
```

### State information directory

In Linux, the [state information](StateInformation.md) is stored by default in `src/ocre/var/lib/ocre`, relative to the current directory. If the build includes images, it puts them there, inside the build directory.

Whenever an Ocre context is created, this working directory is created if it does not exist, and used as the state information directory.
