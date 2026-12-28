<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Linux application

This page shows how to add the [Ocre Library](OcreLibrary.md) to a CMake project for Linux, and how to run a first container with it. The same page for the other systems is the one for [NuttX](CustomNuttxApplication.md) and for [Zephyr](CustomZephyrApplication.md).

Here, the library is linked statically to the application. This is what we recommend. Other build systems, and other ways to link it, are possible but not documented.

## Prerequisites

Use the [Devcontainer](../Devcontainers.md), or install the tools of the [Building for Linux](../Linux.md#tools-for-ubuntu) page, so that you can compile Ocre.

## CMake project integration

Say we have any CMake project with a structure like:

```text
.
├── CMakeLists.txt
└── main.c
```

The contents of `CMakeLists.txt` are as follows:

```cmake
cmake_minimum_required(VERSION 3.20)

project(my_project)

add_executable(app main.c)
```

And the contents of `main.c` are as follows:

```c
#include <stdio.h>

int main() {
    printf("Hello, World!\n");
    return 0;
}
```

`Hello, World!` is being printed to the console from native code.

To add Ocre to this project, if you are in a Git repository, we can add it as a git submodule:

```sh
git submodule add https://github.com/project-ocre/ocre-runtime.git
git submodule update --init --recursive
```

Or if you are not in a Git repository, we can just clone the repository:

```sh
git clone --recursive https://github.com/project-ocre/ocre-runtime.git
```

So we have a directory structure like:

```text
.
├── CMakeLists.txt
├── main.c
└── ocre-runtime
    └── ...
```

Then, we can add the following lines to `CMakeLists.txt`:

```cmake
add_subdirectory(ocre-runtime)

target_link_libraries(app PRIVATE OcreCore)
```

And now just try to build the project:

```sh
mkdir build
cd build
cmake ..
make
```

If this works, the Ocre Library can be built together with your application. The next section uses it.

## Use Ocre from your application

Replace `main.c` with the [example of the Ocre Library](OcreLibrary.md#a-first-container), which is explained there. Use another working directory, so that the images are easy to find:

```c
	struct ocre_context *ocre = ocre_create_context("/tmp/ocre", NULL);
```

Build again, by running `make` in the build directory.

The images are in the `images` directory of the working directory. Create it, and copy the image of the mini sample to it, with the name `hello.wasm`. From the build directory:

```sh
mkdir -p /tmp/ocre/images
cp ../ocre-runtime/src/samples/mini/hello-world.wasm /tmp/ocre/images/hello.wasm
```

Now you can run your application:

```sh
./app
```

It runs the `hello.wasm` container, and then prints its exit code. To use your own image, check [Create and run containers](../../using/CreateAndRunContainers.md).

## Containers after a restart of your application

By default, `ocre_destroy_context()` removes the containers, and what is left of the containers after a crash is removed by the next `ocre_create_context()`. Build with `OCRE_KEEP_CONTAINERS` to keep them in the working directory:

```sh
cmake .. -DOCRE_KEEP_CONTAINERS=ON
```

[Containers that start again](ContainerLifetime.md#containers-after-a-restart) explains how to use this. It is the same on all the systems. The settings of the containers, with their environment variables, are saved in files that only the user of your application can read.

The [daemon](../../using/modes/daemon.md) and [daemonless](../../using/modes/daemonless.md) programs also keep their containers, but in another way, so they do not need this option.

For more information, check the [Linux build system](../../contributing/BuildSystemLinux.md) documentation.
