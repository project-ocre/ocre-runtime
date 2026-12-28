<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Adding Ocre Zephyr module to a custom Zephyr application

This page is for developers who have a Zephyr application, and want to run containers from it with the Ocre Library. It shows how to add the Ocre module to the build, and how to use the functions for containers that start again, remove themselves, or stay after a restart of the device.

These functions are the same on Linux and NuttX. For the build there, check [Linux application](EmbeddingOcre.md) and [Get started with NuttX](GetStartedNuttx.md#add-it-to-your-own-system).

Ocre comes with a few samples to get you going fast:

- [`src/samples/mini/zephyr`](samples/mini.md)
- [`src/samples/demo/zephyr`](samples/demo.md)
- [`src/samples/firmware/zephyr`](samples/firmware.md)

However, in most products, you will want your own application that controls Ocre.

## Add the module

Assuming you have a working Zephyr build workspace, for example:

```sh
cd ~/zephyrproject
ls -1a
```

Output includes:

```text
.west
zephyr
modules
```

You can add Ocre as a Zephyr module alongside the other directories (or anywhere else):

```sh
cd ~/zephyrproject
git clone --recursive https://github.com/project-ocre/ocre-runtime.git
```

And include the Ocre Zephyr module in the build:

```sh
export EXTRA_ZEPHYR_MODULES=~/zephyrproject/ocre-runtime
```

The `ocre` command line is also part of the module. [Below](#the-ocre-command) is how to add it to your application.

Your application controls Ocre with `#include <ocre/ocre.h>` and calls to its API. So the build system of Zephyr has to link the Ocre Library to your application. Edit `CMakeLists.txt` of your application and add:

```cmake
target_link_libraries(app
    PUBLIC
    OcreCore
)
```

The configuration of your application needs at least `CONFIG_OCRE=y`, larger stacks, and a storage partition for the images. [Configuration for Zephyr](ZephyrConfiguration.md) has the options to start from, and what each feature needs.

Then build your application as usual. The first calls are the same as in the example for a [Linux application](EmbeddingOcre.md#using-ocre-from-your-application), and the `mini` sample has them for Zephyr (`src/samples/mini/main.c`).

## The ocre command

The [`ocre` command](cli/firmware.md) of the Zephyr shell has two parts, as on Linux and NuttX. A thread of your application is the server: it has the context with the containers. The command only sends requests to it. So a command that waits, such as `ocre wait`, never blocks the other shells, and your application can use the same context.

1. Enable `CONFIG_OCRE_SHELL=y`, and link your application to `OcreShell`.

2. Add the command to the shell:

   ```c
   #include <zephyr/shell/shell.h>

   #include <ocre/shell/zephyr.h>

   static int cmd_ocre(const struct shell *sh, size_t argc, char **argv)
   {
   	return ocre_shell_zephyr(sh, argc, argv);
   }

   SHELL_CMD_REGISTER(ocre, NULL, "Ocre Runtime management", cmd_ocre);
   ```

3. After you have created the context, start the server in a thread that has nothing else to do, for example the main one:

   ```c
   if (!ocre_shell_zephyr_listen()) {
   	ocre_shell_zephyr_serve(context);
   }
   ```

   `ocre_shell_zephyr_serve()` does not return. The shell of Zephyr starts before `main()`, so the [firmware](samples/firmware.md) sample calls `ocre_shell_zephyr_listen()` earlier, in a function for `SYS_INIT()`. Then a command that is typed too early waits, and does not fail.

The server also starts the containers that [have to run after a restart](#containers-after-a-restart), so do not call `ocre_context_start_at_boot()` yourself. What each command needs is in [Limits](ZephyrConfiguration.md#limits).

## Containers that start again or remove themselves

These two options are for detached containers, so that your application does not have to wait for them:

- With `restart` in `struct ocre_container_args`, the container starts again after it exits. The policies are the ones of [`ocre run --restart`](cli/commands.md#container-create). `ocre_container_stop()` and `ocre_container_kill()` end this.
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

The last parameter of these functions is for [the reason of a failure](EmbeddingOcre.md#why-something-failed). `NULL` means that you do not need it.

The same is necessary if several threads use the containers, and one of them can remove what another one is using. The `ocre` command does this too.

## Containers after a restart

By default, the containers are only in RAM. After a restart of the device, your application has to create them again, also the ones with a restart policy. This section is also true for an application on NuttX, and on Linux with the build option [`OCRE_KEEP_CONTAINERS`](EmbeddingOcre.md#containers-after-a-restart-of-your-application).

With `CONFIG_OCRE_KEEP_CONTAINERS=y`, they are saved in the working directory, except for the ones with `auto_remove`:

- `ocre_create_context()` loads them. They are not running yet, and all of them are **Created**. If one of them cannot be used, for example because this firmware does not have its runtime engine, it is in the state **Error**, and it can only be removed.
- `ocre_context_start_at_boot()` starts the ones that have to run, according to their [restart policy](cli/commands.md#start-at-boot). Call it once, when your drivers and the network are ready.
- `ocre_destroy_context()` kills the containers, but does not remove the ones that are saved.

So look if a container is already there before you create it:

```c
struct ocre_context *context = ocre_create_context(NULL, NULL);

/* Only the first time. Then the container is in the flash. */

if (!ocre_context_get_container_by_id(context, "sensor", NULL)) {
    const struct ocre_container_args args = {.restart = "always"};
    struct ocre_error error;
    struct ocre_container *container =
        ocre_context_create_container(context, "sensor.wasm", "sensor", true, &args, &error);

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

See [Get Started with Zephyr](GetStartedZephyr.md) for more information, and [Configuration for Zephyr](ZephyrConfiguration.md) for the options that your application needs. The [design](Design.md) explains the contexts, the containers and their states.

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
