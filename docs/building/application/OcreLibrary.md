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
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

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

	int fd = open("hello.tar", O_RDONLY);
	if (fd < 0) {
		perror("hello.tar");
		return 1;
	}

	rc = ocre_context_load_image(ocre, fd, "hello:1.0", NULL, &error);
	close(fd);
	if (rc) {
		fprintf(stderr, "Failed to load the image: %s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	struct ocre_container *hello = ocre_context_create_container(ocre, "hello:1.0", NULL, false, NULL, &error);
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
3. `ocre_context_load_image()` stores the [image](#images) of the file `hello.tar` in the working directory, with the name `hello:1.0`. It is still there the next time, so this is only necessary once. On NuttX and Zephyr, use the complete path of the file, such as `/data/hello.tar` or `/lfs/hello.tar`. On Zephyr, the build can also [put the image into the storage](../Zephyr.md#build-time-variables), and then this part is not needed. An application with a network can also [download it from a registry](#images), with `ocre_context_pull_image()`.
4. `ocre_context_create_container()` creates a container of this image.
5. `ocre_container_start()` starts it. This container is not detached, so this function returns when the container has ended.
6. `ocre_container_wait()` tells how it ended. The third argument is only to [cancel the call](#cancel-a-call-that-waits), and -1 means never.
7. The last three functions remove the container, and release everything.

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

  The header `ocre/context.h` describes all the members. If the image [needs](#what-an-image-needs) something, it must be there.
- Where to put [the reason of a failure](#why-something-failed), or `NULL`.

## Images

An application gets its [images](../../using/Images.md) with these functions. The function that creates a container never downloads one: if the image is not there, `ocre_context_create_container()` fails with `OCRE_ERROR_NOT_FOUND`. So your application decides when it uses the network. The commands `ocre create` and `ocre run` are different: they download a missing image first, with `ocre_context_pull_image()`.

| Function | What it does |
|----------|--------------|
| `ocre_context_pull_image()` | Downloads an image from a registry. The name must be a [full name](../../using/Images.md#full-names-and-local-names), except if there is a [default registry](../../using/Images.md#a-default-registry). If it is already here, this asks the registry for the newest version |
| `ocre_context_load_image()` | Reads images from a file descriptor, in the format of `ocre load`. It only reads forward, so this can also be a pipe or a socket |
| `ocre_context_download_image()` | The same for a file on a web server, with http or https |
| `ocre_context_save_image()` | Writes one or more images to a file descriptor |
| `ocre_context_get_images()` | Calls a function for each image, with its name, digest, platform, size and date |
| `ocre_context_inspect_image()` | Calls a function for each [field](../../using/cli/ocre.md#ocre-image-inspect) of an image, with its name and its value. So your application can show to a user what an image needs, and ask |
| `ocre_context_tag_image()` | Gives an image another name |
| `ocre_context_remove_image()` | Removes a name, and with the last one the image |
| `ocre_context_prune_images()` | Removes all the images that nobody uses, as [`ocre image prune`](../../using/cli/ocre.md#ocre-image-prune), and calls a function for each one |

This is how to download an image if it is not there yet. `ocre_context_get_images()` always needs a function, so this one does nothing:

```c
static void ignore_image(void *arg, const struct ocre_image *image)
{
}
```

```c
int rc = ocre_context_get_images(ocre, "ghcr.io/user/hello:1.0", ignore_image, NULL, &error);

if (rc && error.code == OCRE_ERROR_NOT_FOUND) {
	ocre_error_clear(&error);
	rc = ocre_context_pull_image(ocre, "ghcr.io/user/hello:1.0", -1, NULL, &error);
}

if (rc) {
	fprintf(stderr, "Failed to get the image: %s\n", error.text);
	ocre_error_clear(&error);
}
```

- For a file, the name is the one for the image, instead of the one in the file. With `NULL`, this is the one in the file.
- After the name, `ocre_context_pull_image()` and `ocre_context_download_image()` have a terminal for the progress on Linux, or -1.
- All of them can get a `struct ocre_image_options`. `platform` and `plain_http` are the ones of [`ocre pull`](../../using/cli/ocre.md#ocre-image-pull). The function `loaded` is called for each image that was stored, and `warning` for what the user should know. `NULL` means the defaults.
- `ocre_context_pull_image()`, `ocre_context_download_image()` and `ocre_context_login()` need one more library or option: on Linux, link `OcrePull`. On NuttX, enable `CONFIG_NETUTILS_WEBCLIENT`. On Zephyr, enable `CONFIG_OCRE_DOWNLOAD`, and link `OcrePull`. The other functions are always there.
- The [trusted keys](../../using/SignedImages.md#trust-a-key), the file [`registries`](../../using/Images.md#certificates-mirrors-and-http) and `auth.json` are used in the same way as with the `ocre` command. `ocre_context_login()` changes `auth.json`: it saves a user and a password, or removes them with `NULL` as the user. There is no function to change the keys and `registries`, so that only someone who can write these files decides whom the device trusts.
- If your application has its image in its own memory, write it to a file, as the [mini](../samples/mini.md) sample, or to a pipe from another thread.
- The same image can be loaded as often as you want. What is already here is not stored twice.

### What an image needs

An image can [need](../../containers/ImageFormat.md#needs) a virtual file, an environment variable or a capability. Ocre compares this with your `struct ocre_container_args`:

- If something required is missing, or does not fit, `ocre_context_create_container()` fails, and the text of the error has the [complete list](../../using/Images.md#what-an-image-needs).
- To switch off a need, write its name in the list `no_needs`: `.no_needs = (const char *[]){"led", NULL}`. With `"all"`, nothing is checked, and Ocre mounts nothing by itself.
- For the warnings, for example about something optional, give a function. Ocre calls it once for each one, before `ocre_context_create_container()` returns. Without it, you do not get them:

```c
static void show_warning(void *arg, const char *text)
{
	fprintf(stderr, "Warning: %s\n", text);
}

const struct ocre_container_args arguments = {
	.devices = (const char *[]){"/dev/server=tcp_client,dst=192.168.1.7,port=5000", NULL},
	.warning = show_warning,
};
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
- After a failure, `text` is never `NULL`. It is one line, without a line feed. The only exception is an image that [needs](#what-an-image-needs) more than what you give: then there is one line for each need. The text can change in another version of Ocre, so a program must only look at the code.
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

The [design](../../how-it-works/Design.md#library-contexts-and-containers) explains the contexts, the containers and their states. All the functions are in the headers `ocre/library.h`, `ocre/context.h` and `ocre/container.h`, and in the API reference of the [rendered documentation](../../contributing/RenderDocs.md). A few of them only work on some systems, such as the ones for the logs of the containers. The comment of each function says it.
