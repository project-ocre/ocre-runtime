<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Containers that start again

This page is for developers of an application that uses the [Ocre Library](OcreLibrary.md). It shows how to use the functions for containers that start again, remove themselves, or stay after a restart. They are the same on all the systems.

## Containers that start again or remove themselves

With these two options, your application does not have to take care of a container after it has started it:

- With `restart` in `struct ocre_container_args`, the container starts again after it exits. This needs a detached container. The policies are the ones of [`ocre run --restart`](../../using/cli/ocre.md#ocre-container-create). `ocre_container_stop()` and `ocre_container_kill()` end this.
- With `auto_remove` in the same structure, the container is removed when it exits.

Only use one of them. With both, `ocre_context_create_container()` fails.

A container with `auto_remove` can be gone at any time after it was started, and then the pointer to it is not valid anymore. If your application needs it later, hold the container **before** you start it:

```c
if (!ocre_context_hold_container(context, container)) {
    ocre_container_start(container, NULL);

    /* The pointer is valid until here, also if the container has already removed itself */

    ocre_container_release(container);
}
```

Or look for the container by its ID, and hold it while you use it:

```c
struct ocre_container *container = ocre_context_get_container_by_id(context, "my-container", NULL);

if (container && !ocre_context_hold_container(context, container)) {
    ocre_container_kill(container, NULL);
    ocre_container_release(container);
}
```

The last parameter of these functions is for [the reason of a failure](OcreLibrary.md#why-something-failed). `NULL` means that you do not need it.

The same is necessary if several threads use the containers, and one of them can remove what another one is using. The `ocre` command does this too.

## Containers after a restart

By default, the containers are only in memory. After a restart of the device, or of your application, you have to create them again, also the ones with a restart policy. To keep them, set this option when you build Ocre:

| System | Option | Default |
|--------|--------|---------|
| Linux | `-DOCRE_KEEP_CONTAINERS=ON`, for [`cmake`](CustomLinuxApplication.md#containers-after-a-restart-of-your-application) | Off |
| NuttX | `CONFIG_OCRE_KEEP_CONTAINERS=y` | On with `ocred` and `CONFIG_OCRE_FILESYSTEM`, otherwise off |
| Zephyr | `CONFIG_OCRE_KEEP_CONTAINERS=y` | Off. The `firmware` sample enables it |

Then they are saved in the working directory, except for the ones with `auto_remove`:

- `ocre_create_context()` loads them. They are not running yet, and all of them are **Created**. If one of them cannot be used, for example because this build does not have its runtime engine, it is in the state **Error**, and it can only be removed. If the settings of a container could not be read, for example because there was not enough memory, nobody knows what it uses. Then no image and no volume can be removed until the next start of the program, or until this container is removed. A container always keeps the version of the image and the runtime engine with which it was created. So if a tag moves, only a new container uses the new version.
- `ocre_context_start_at_boot()` starts the ones that have to run, according to their [restart policy](../../using/cli/ocre.md#start-at-boot). Call it once, when your drivers and the network are ready.
- `ocre_destroy_context()` kills the containers, but does not remove the ones that are saved.

So look if a container is already there before you create it:

```c
struct ocre_context *context = ocre_create_context(NULL, NULL);

/* Only the first time. Then the container is in the working directory. */

if (!ocre_context_get_container_by_id(context, "sensor", NULL)) {
    const struct ocre_container_args args = {.restart = "always"};
    struct ocre_error error;
    struct ocre_container *container =
        ocre_context_create_container(context, "ghcr.io/user/sensor:1.0", "sensor", true, &args, &error);

    if (!container) {
        printf("Failed to create container: %s\n", error.text);
    } else {
        ocre_container_start(container, NULL);
    }

    ocre_error_clear(&error);
}

/* ... start the network ... */

if (ocre_context_start_at_boot(context)) {
    printf("Some of the containers did not start\n");
}
```

File descriptors cannot be saved. After a restart, the containers use the default ones, as if they had been created without them.

### A container that resets the device

If a container resets the device each time that it runs, for example because of a bug in a driver, it does so again after each restart. So give the user some time to remove it before you call `ocre_context_start_at_boot()`. The firmware sample waits for 5 seconds.

You can also leave the containers out if the watchdog has reset the device:

- On Linux, an application that crashes does not reset the computer, so this is not necessary.
- On NuttX, `boardctl()` with `BOARDIOC_RESET_CAUSE` tells the cause, with `CONFIG_BOARDCTL_RESET_CAUSE=y`. The board must have this function, and it decides which value means the watchdog. In the version of NuttX that we test, only a few boards have it, and not the Pico Plus 2 W and the ESP32-S3-DevKitC-1.
- On Zephyr, `hwinfo_get_reset_cause()` tells it. This needs `CONFIG_HWINFO=y`, and a driver for your chip.

For example, with Zephyr:

```c
#include <zephyr/drivers/hwinfo.h>

uint32_t cause = 0;

hwinfo_get_reset_cause(&cause);
hwinfo_clear_reset_cause();

if (!(cause & RESET_WATCHDOG)) {
    ocre_context_start_at_boot(context);
}
```

### Before a restart

There are two ways to stop a container, and they do not mean the same:

| Function | What it means | After the restart, with `unless-stopped` |
|----------|---------------|-------------------------------------------|
| `ocre_container_stop()` and `ocre_container_kill()`, also with `_and_wait` | The user does not want this container to run anymore | It does not start |
| `ocre_context_stop_containers()` | All the containers have to end now, because the device or the application ends | It starts again, if it was running |

A container with `always` starts again in both cases. So before a restart, use the second one:

```c
/* They have 10 seconds to save their data. Then they are killed. */

ocre_context_stop_containers(context, 10000);
```

Then restart:

- On Linux, [end your application](CustomLinuxApplication.md#containers-after-a-restart-of-your-application).
- On NuttX, call `boardctl(BOARDIOC_RESET, 0)`. This needs `CONFIG_BOARDCTL_RESET=y`.
- On Zephyr, call `sys_reboot(SYS_REBOOT_COLD)`. This needs `CONFIG_REBOOT=y`.

Without this call, nothing is lost except for what the containers did not save: it is the same as if the power was lost.

### What is written to the flash

| What happens | What is written |
|--------------|-----------------|
| A container is created | A directory and a small file |
| A container with `always` or `unless-stopped` is started | An empty file, only if it is not there yet |
| A container with `unless-stopped` is stopped or killed | The empty file is removed |
| A container is removed | Its directory is removed |
| A container exits, fails, or starts again by itself, and the device restarts | **Nothing** |
| Anything with a container with `auto_remove` | Nothing, except for its own files |

This is the same on Linux, where the working directory is on a disk. In littlefs, which NuttX and Zephyr use for the flash, a directory needs two blocks. So each container needs 8 KB if the blocks have 4 KB. If its settings are too large to be in the directory itself, it needs one more block. On Zephyr, this is the case with more than 256 bytes, the `cache-size` in `fstab.overlay`. A container with the `filesystem` capability also has a directory for its files.

The exit codes and the logs are not saved, because this would be a write each time that a container exits.

If the flash is full, `ocre_context_create_container()` fails and nothing is left. If the power is lost in the middle, the container is there completely or not at all.

**The settings are not encrypted.** The environment variables are a part of them. NuttX and Zephyr have no users, so whoever can read the flash can also read the passwords and keys that are there. On Linux, only the user of your application can read these files.
