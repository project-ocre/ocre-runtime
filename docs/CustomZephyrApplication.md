<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Adding Ocre Zephyr module to a custom Zephyr application

Ocre comes with a few samples to get you going fast:

- [`src/samples/mini/zephyr`](samples/mini.md)
- [`src/samples/demo/zephyr`](samples/demo.md)
- [`src/samples/firmware/zephyr`](samples/firmware.md)

However in most real-world scenarios, you will want to create your own application that controls Ocre.

This will guide you through the process of adding Ocre to an already existing Zephyr application.

Assuming you have a working zephyr build workspace, for example:

```sh
cd ~/zephyrproject
ls -1a
```

Output includes:

```
.west
zephyr
modules
```

You can add Ocre as a Zephyr module alongside the other directories (or anywhere else):

```sh
cd ~/zephyrproject
git clone --recursive https://github.com/project-ocre/ocre-runtime.git
```

And we can add include the Ocre Zephyr module in the build:

```sh
export EXTRA_ZEPHYR_MODULES=~/zephyrproject/ocre-runtime
```

The `ocre` command line is also part of the module: enable it with `CONFIG_OCRE_SHELL=y`, and link your application to `OcreShell`. But the code that adds the command to the Zephyr shell is in the firmware sample (`src/samples/firmware/zephyr`).

You probably want your application to control Ocre, being able to `#include <ocre/ocre.h>` and make calls to its API, so you need to tell Zephyr build system to make Ocre Runtime available to your application:

Edit `CMakeLists.txt` on your application and add:

```
target_link_libraries(app
    PUBLIC
    OcreCore
)
```

And you can continue building your application normally, which should be able to use Ocre.

## Containers that start again or remove themselves

These two options are for detached containers, so that your application does not have to wait for them:

- With `restart` in `struct ocre_container_args`, the container starts again after it exits. The policies are the ones of [`ocre run --restart`](OcreCli.md#container-create). `ocre_container_stop()` and `ocre_container_kill()` end this.
- With `auto_remove` in `ocre_context_create_container()`, the container is removed when it exits.

Only use one of them. With both, `ocre_context_create_container()` fails and returns `NULL`.

A container with `auto_remove` can be gone at any time after it was started, and then the pointer to it is not valid anymore. If your application needs it later, hold the container **before** you start it:

```c
if (!ocre_context_hold_container(context, container)) {
    ocre_container_start(container);

    /* The pointer is valid until here, also if the container has already removed itself */

    ocre_container_release(container);
}
```

Or look for the container by its ID, and hold it while you use it:

```c
struct ocre_container *container = ocre_context_get_container_by_id(context, "my-container");

if (container && !ocre_context_hold_container(context, container)) {
    ocre_container_kill(container);
    ocre_container_release(container);
}
```

The same is necessary if several threads use the containers, and one of them can remove what another one is using. The `ocre` command does this too.

## Containers after a restart

By default, the containers are only in RAM. After a restart of the device, your application has to create them again, also the ones with a restart policy.

With `CONFIG_OCRE_KEEP_CONTAINERS=y`, they are saved in the working directory, except for the ones with `auto_remove`:

- `ocre_create_context()` loads them. They are not running yet, and all of them are **Created**. If one of them cannot be used, for example because this firmware does not have its runtime engine, it is in the state **Error**, and it can only be removed.
- `ocre_context_start_at_boot()` starts the ones that have to run, according to their [restart policy](OcreCli.md#start-at-boot). Call it once, when your drivers and the network are ready.
- `ocre_destroy_context()` kills the containers, but does not remove the ones that are saved.

So look if a container is already there before you create it:

```c
struct ocre_context *context = ocre_create_context(NULL);

/* Only the first time. Then the container is in the flash. */

if (!ocre_context_get_container_by_id(context, "sensor")) {
    const struct ocre_container_args args = {.restart = "always"};
    struct ocre_container *container = ocre_context_create_container(context, "sensor.wasm", NULL, "sensor", true,
                                                                     false, &args, -1, -1, -1);

    if (container) {
        ocre_container_start(container);
    }
}

/* ... start the network ... */

if (ocre_context_start_at_boot(context)) {
    printf("Some of the containers did not start\n");
}
```

File descriptors cannot be saved. After a restart, the containers use the default ones, as if they had been created with `-1`.

### A container that resets the device

If a container resets the device each time that it runs, for example because of a bug in a driver, it does so again after each restart. So give the user some time to remove it before you call `ocre_context_start_at_boot()`. The firmware sample waits for 5 seconds. You can also leave the containers out if the watchdog has reset the device:

```c
#include <zephyr/drivers/hwinfo.h>

uint32_t cause = 0;

hwinfo_get_reset_cause(&cause);
hwinfo_clear_reset_cause();

if (!(cause & RESET_WATCHDOG)) {
    ocre_context_start_at_boot(context);
}
```

This needs `CONFIG_HWINFO=y`, and a driver for your chip.

### Before you reset the device

There are two ways to stop a container, and they do not mean the same:

| Function | What it means | After the restart, with `unless-stopped` |
|----------|---------------|-------------------------------------------|
| `ocre_container_stop()` and `ocre_container_kill()` | The user does not want this container to run anymore | It does not start |
| `ocre_context_stop_containers()` | All the containers have to end now, because the device or the application ends | It starts again, if it was running |

A container with `always` starts again in both cases. So before a reset, use the second one:

```c
/* They have 10 seconds to save their data. Then they are killed. */

ocre_context_stop_containers(context, 10000);
sys_reboot(SYS_REBOOT_COLD);
```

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

In littlefs, a directory needs two blocks. So each container needs 8 KB of the storage partition if the blocks have 4 KB. If its settings have more than 256 bytes, which is the `cache-size` in `fstab.overlay`, it needs one more block. A container with the `filesystem` capability also has a directory for its files.

The exit codes and the logs are not saved, because this would be a write each time that a container exits.

If the flash is full, `ocre_context_create_container()` fails and nothing is left. If the power is lost in the middle, the container is there completely or not at all.

**The settings are not encrypted, and Zephyr has no users.** The environment variables are a part of them, so who can read the flash can also read the passwords and keys that are there.

## More information

See [Get Started with Zephyr](GetStartedZephyr.md) for more information, and [Configuration for Zephyr](ZephyrConfiguration.md) for the options that your application needs.

Also, check the comments in the headers in `src/ocre/include/ocre` for more information on how to use Ocre in your application. They are also the API reference in the [rendered documentation](RenderDocs.md).

## Certificates for https

To download images from an https server, the application needs `CONFIG_OCRE_DOWNLOAD_HTTPS=y`, and the certificates of the authorities that you trust. If they never change, [give them to the build](ZephyrConfiguration.md#trusted-certificates).

If the application gets them while it runs, for example from a file, add them with the security tag `CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG`:

```c
#include <zephyr/net/tls_credentials.h>

/* One or more certificates in the PEM format, with the null character at the end */
static const char ca[] = "-----BEGIN CERTIFICATE-----\n...";

int rc = tls_credential_add(CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, ca, sizeof(ca));
```

Zephyr does not copy them, so they must stay in memory. Do this before the first download: then Ocre does not use the ones from the build. To replace them later, first call `tls_credential_delete()` with the same tag and type.

If your workspace does not use the `west.yml` of Ocre, make sure that it has the modules `mbedtls`, `tf-psa-crypto` and `tf-psa-crypto-drivers`.
