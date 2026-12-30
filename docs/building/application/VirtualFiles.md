<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Virtual files in the library

An application that uses the Ocre Library gives [virtual files](../../using/vfs/README.md) to a container with the member `devices` of `struct ocre_container_args`. It is a list of texts, which ends with `NULL`. Each one is what the option `-D` of the command line would get:

<!-- file: library.c -->

```c
#include <stdio.h>
#include <stdlib.h>

#include <ocre/ocre.h>

int main(void)
{
	const char *devices[] = {
		"/dev/null=null",
		"/var/log/app.log=null",
		NULL,
	};
	const struct ocre_container_args arguments = {.devices = devices};
	struct ocre_error error;
	int status;

	if (ocre_initialize(NULL)) {
		return EXIT_FAILURE;
	}

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	if (!context) {
		return EXIT_FAILURE;
	}

	struct ocre_container *container =
		ocre_context_create_container(context, "verbose:1.0", NULL, true, &arguments, &error);
	if (!container) {
		fprintf(stderr, "Failed to create container: %s\n", error.text);
		ocre_error_clear(&error);
		return EXIT_FAILURE;
	}

	if (ocre_container_start(container, NULL) || ocre_container_wait(container, &status, -1, NULL)) {
		return EXIT_FAILURE;
	}

	printf("The container ended with %d\n", OCRE_WEXITSTATUS(status));

	ocre_destroy_context(context);
	ocre_deinitialize();

	return EXIT_SUCCESS;
}
```

The working directory needs the image `verbose:1.0` of the [driver `null`](../../using/vfs/drivers/null.md#example). [Ocre Library](OcreLibrary.md#a-first-container) shows how to load it. Then the container and the application write:

<!-- output: library -->

```
The sum is 5050
The container ended with 0
```

[Ocre Library](OcreLibrary.md) explains how to build it. On Linux and NuttX, virtual files are already enabled. On Zephyr, also set `CONFIG_OCRE_VFS=y`.

## Rules

- The text has the [same rules](../../using/vfs/Mounting.md#the-option) as in the command line, also for `\`. But there is no shell, so it does not need quotes. In C, write `\\` for each `\`.
- Ocre copies what it needs. The list and the texts can be freed after `ocre_context_create_container()` returns.
- The files also have to fit what the [image needs](OcreLibrary.md#what-an-image-needs).
- If something is wrong, `ocre_context_create_container()` returns `NULL`, and its last parameter tells [what it is](../../using/vfs/Mounting.md#errors).
- `ocre_check_device()` only checks if the text has the right form, for example to give a better message to a user. It does not know which drivers there are.
- The drivers get the virtual files when the container is created, and lose them when it is removed, with `ocre_context_remove_container()` or `ocre_destroy_context()`. In between, the container can be started many times.
- All the drivers run in the process of your application, with its permissions.

An application can also add its [own drivers](WritingDrivers.md).
