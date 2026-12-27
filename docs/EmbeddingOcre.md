<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Add Ocre Runtime to a custom Linux Application

This page is for developers who want to run containers from their own Linux application, with the Ocre Library. It shows how to add the library to a CMake project, and how to create and start a first container.

The functions of the library are the same on all the systems. For a Zephyr application, check [Custom Zephyr Application](CustomZephyrApplication.md), and for NuttX, [Get started with NuttX](GetStartedNuttx.md#add-it-to-your-own-system).

Here, the library is linked statically to the application. This is what we recommend. Other build systems, and other ways to link it, are possible but not documented.

## Prerequisites

Use the [Devcontainer](Devcontainers.md), follow the [Get started with Linux](GetStartedLinux.md) guide or set up a [Native Build](NativeBuild.md) development environment, so that you can compile Ocre.

## CMake Project Integration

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

## Using Ocre from your application

Now replace the `main.c` contents with:

```c
#include <stdbool.h>
#include <stdio.h>

#include <ocre/ocre.h>

int main(void)
{
	struct ocre_error error;
	int status;

	int rc = ocre_initialize(NULL);
	if (rc) {
		fprintf(stderr, "Failed to initialize the runtime engines\n");
		return 1;
	}

	struct ocre_context *ocre = ocre_create_context("/tmp/ocre", &error);
	if (!ocre) {
		fprintf(stderr, "Failed to create ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	struct ocre_container *hello = ocre_context_create_container(ocre, "hello.wasm", NULL, false, NULL, &error);
	if (!hello) {
		fprintf(stderr, "Failed to create container: %s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	rc = ocre_container_start(hello, &error);
	if (rc) {
		fprintf(stderr, "Failed to start container: %s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	if (!ocre_container_wait(hello, &status, -1, NULL) && OCRE_WIFEXITED(status)) {
		printf("The container ended with the exit code %d\n", OCRE_WEXITSTATUS(status));
	}

	ocre_context_remove_container(ocre, hello, NULL);
	ocre_destroy_context(ocre);
	ocre_deinitialize();

	return 0;
}
```

This code creates an Ocre context with `/tmp/ocre` as the [working directory](StateInformation.md). Then it creates and starts a container with the image `hello.wasm`, which we will copy from the mini sample. At the end, it reads how the container ended, removes it, and releases everything. The third argument of `ocre_container_wait()` can be a file descriptor that ends the wait, for example one end of a pipe. With -1, it always waits until the container has ended.

The arguments of `ocre_context_create_container()` after the image are:

- The name of the container. With `NULL`, it gets a random one.
- If it is detached. Here it is not, so `ocre_container_start()` only returns after the container has ended.
- A `struct ocre_container_args` with everything else, or `NULL`. Only set what you need, because zero is always the default:

  ```c
  const struct ocre_container_args arguments = {
  	.argv = (const char *[]){"--verbose", NULL},
  	.mounts = (const char *[]){"my-data:/data", "/etc/app.conf:/etc/app.conf:ro", NULL},
  	.auto_remove = true,
  };
  ```

  The header `ocre/context.h` describes all the members.
- Where to put [the reason of a failure](#why-something-failed), or `NULL`.

The [design](Design.md#library-contexts-and-containers) explains contexts, containers and their states. To use your own container image, check [Create and run custom containers](CreateAndRunCustomContainer.md).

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

It runs the `hello.wasm` container, and then prints its exit code. Without the image, it prints:

```text
Failed to create container: Image 'hello.wasm' does not exist
```

## Why something failed

The functions that can fail because of the user or of the system have a pointer to a `struct ocre_error` as their last parameter. After a failure, it has a code for your program, and a text for the user:

```c
struct ocre_error error;

if (ocre_context_remove_container(ocre, container, &error)) {
	if (error.code == OCRE_ERROR_IN_USE) {
		/* It is still running */
	}

	fprintf(stderr, "Failed to remove container: %s\n", error.text);
}

ocre_error_clear(&error);
```

| Code | Meaning |
|------|---------|
| `OCRE_ERROR_NONE` | There is no error, and `text` is `NULL` |
| `OCRE_ERROR_NOT_FOUND` | There is no such container, image or volume |
| `OCRE_ERROR_EXISTS` | There is already a container or an image with this name |
| `OCRE_ERROR_IN_USE` | The container is running, a container uses the image or the volume, or somebody uses the working directory |
| `OCRE_ERROR_NOT_RUNNING` | Only a running container can do this |
| `OCRE_ERROR_FAILED` | Everything else. The text has the reason |

- You do not have to initialize the structure. Each function first empties it, without freeing anything. So call `ocre_error_clear()` before you use it again, or the text is lost.
- After a failure, `text` is never `NULL`. It is one line, without a line feed. It can change in another version of Ocre, so a program must only look at the code.
- `ocre_error_clear()` frees the text. It is also possible after a success, and more than once.
- With `NULL` instead of the pointer, you only get the value that the function returns.

The log of Ocre only has the problems of the system, such as a full disk, and what happens when nobody asked for it, for example when a container starts again by itself. A mistake in what your application asks for is not there.

## Containers after a restart of your application

By default, `ocre_destroy_context()` removes the containers, and what is left of the containers after a crash is removed by the next `ocre_create_context()`. Build with `OCRE_KEEP_CONTAINERS` to keep them in the working directory:

```sh
cmake .. -DOCRE_KEEP_CONTAINERS=ON
```

Then `ocre_create_context()` loads the containers of the last time, except for the ones that were created with `auto_remove`. They are not running yet. Two functions belong to this:

- `ocre_context_start_at_boot()` starts the containers that have to run, according to their [restart policy](cli/commands.md#start-at-boot). Call it once, when your application is ready.
- `ocre_context_stop_containers()` stops all of them, because your application ends. The ones that do not end in the given time are killed. The next time, `ocre_context_start_at_boot()` starts the same containers again.

This is different from `ocre_container_stop()`, which means that the user does not want this container to run anymore. A container with the policy `unless-stopped` then also does not start the next time.

```c
/* At the end of your application. The containers have 10 seconds to save their data. */

ocre_context_stop_containers(ocre, 10000);
ocre_destroy_context(ocre);
ocre_deinitialize();
```

[Custom Zephyr Application](CustomZephyrApplication.md#containers-after-a-restart) has more details, which are the same on Linux and NuttX. The settings of the containers, with their environment variables, are saved in files that only the user of your application can read.

The [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs also keep their containers, but in another way, so they do not need this option.

For more information, check the [Linux Build system](BuildSystemLinux.md) documentation. To run something that is not WebAssembly, check [Custom runtime engine](CustomRuntime.md).
