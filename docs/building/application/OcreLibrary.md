<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre Library

With the Ocre Library, your own program runs the containers. There is no `ocre` command and no daemon: your code decides when a container starts, and all of them end together with your program. This is the mode [library](../../using/modes/library.md), and it works on Linux, NuttX and Zephyr.

If `ocred` should run the containers, and your program should only control them, use the [client library](ClientLibrary.md). It has the same functions.

This page shows how to use the library, which is the same on all the systems. First add it to the build of your application:

- [Linux](CustomLinuxApplication.md)
- [NuttX](CustomNuttxApplication.md)
- [Zephyr](CustomZephyrApplication.md)

The [mini](../samples/mini.md) and [demo](../samples/demo.md) samples are such applications, for all three.

## A first container

```c
#include <stdbool.h>
#include <stdio.h>

#include <ocre/ocre.h>

int main(void)
{
	int status;
	struct ocre_error error;

	int rc = ocre_initialize(NULL);
	if (rc) {
		fprintf(stderr, "Failed to initialize the runtime engines\n");
		return 1;
	}

	struct ocre_context *ocre = ocre_create_context(NULL, &error);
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

This is what it does:

1. `ocre_initialize()` prepares the library. Call it once, before everything else. `NULL` means that there is no [custom runtime engine](CustomRuntime.md).
2. `ocre_create_context()` opens a [working directory](../../how-it-works/StateInformation.md), with the images and the files of the containers. `NULL` is the default one of the system.
3. `ocre_context_create_container()` creates a container with the image `hello.wasm`, which must be in the `images` directory of the working directory.
4. `ocre_container_start()` starts it. This container is not detached, so this function returns when the container has ended.
5. `ocre_container_wait()` tells how it ended. The third argument is only to [cancel the call](#cancel-a-call-that-waits), and -1 means never.
6. The last three functions remove the container, and release everything.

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

## Cancel a call that waits

`ocre_container_wait()`, `ocre_container_start_and_wait()` and `ocre_container_logs()` can wait for as long as the container runs. Another part of your program can end the call, for example when a button is pressed or when a time is over. For this, they have the argument `cancel_fd`, a file descriptor such as one end of a pipe. **It must not block,** so set `O_NONBLOCK`. The call ends when there is something to read, whatever it is, or when the other end is closed. The function can also read what is there:

```c
int rc = ocre_container_wait(container, &status, cancel_fd, NULL);
```

| Result | What it means |
|--------|---------------|
| 0 | The container has ended. For `ocre_container_logs()`, everything is written |
| 1 | The call was cancelled. The container goes on, and `status` is not changed |
| Negative | The call failed |

With -1, the call cannot be cancelled. The Ocre Library only looks at the file descriptor from time to time, so it can take half a second until a cancelled call returns. The [client library](ClientLibrary.md#what-is-different-from-the-ocre-library) notices it at once.

If `ocre_container_start_and_wait()` is cancelled, the container was started, and it goes on as if it was detached. This is also true for its output, but what it writes at this moment can still go to the files that you have chosen. With `auto_remove`, it is still removed when it ends. So call `ocre_context_hold_container()` before, if you need the pointer after it.

## More functions

- [Containers that start again](ContainerLifetime.md), remove themselves, or stay after a restart
- [Virtual files in the library](VirtualFiles.md), and how to [write a VFS driver](WritingDrivers.md)
- [Custom runtime engine](CustomRuntime.md), to run something that is not WebAssembly
- `ocre_context_pull_image()` downloads an image. On Linux, also link `OcrePull`. On NuttX, it needs `CONFIG_NETUTILS_WEBCLIENT`. On Zephyr, it needs `CONFIG_OCRE_DOWNLOAD`, and also link `OcrePull`

The [design](../../how-it-works/Design.md#library-contexts-and-containers) explains the contexts, the containers and their states. All the functions are in the headers `ocre/library.h`, `ocre/context.h` and `ocre/container.h`, and in the API reference of the [rendered documentation](../../contributing/RenderDocs.md). A few of them only work on some systems, such as the ones for the logs of the containers. The comment of each function says it.
