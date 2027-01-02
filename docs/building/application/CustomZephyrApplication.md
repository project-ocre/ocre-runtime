<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr application

This page shows how to add the [Ocre Library](OcreLibrary.md) to an application for Zephyr, with or without the `ocre` command. The same page for the other systems is the one for [Linux](CustomLinuxApplication.md) and for [NuttX](CustomNuttxApplication.md).

## Add Ocre to the build

You need a workspace with our version of Zephyr, which is Zephyr 4.5.1 with [our changes](../../contributing/ChangesInZephyr.md). [Zephyr module](../Zephyr.md#zephyr-module) explains how to create one. If you already have a workspace, use the same branch of Zephyr there, and install the Python package `littlefs-python` in its virtual environment. Ocre needs it to create the file system with the images.

For example, this is such a workspace:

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

Your application calls the functions of the Ocre Library, so the build system of Zephyr has to link it to your application. Edit `CMakeLists.txt` of your application and add:

```cmake
target_link_libraries(app
    PUBLIC
    OcreCore
)
```

The configuration of your application needs at least `CONFIG_OCRE=y`, larger stacks, and a storage partition for the images. [Configuration for Zephyr](ZephyrConfiguration.md) has the options to start from, and what each feature needs.

With `EXTRA_ZEPHYR_MODULES`, some defaults of Ocre for the crypto library do not count, because Zephyr reads the ones of `mbedtls` first. The build warns about it. So also set these options:

| Feature | Options |
|---------|---------|
| [Downloads with https](ZephyrConfiguration.md#downloads-with-https) | `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384`. Otherwise, a download fails if the server sends more than 1500 bytes at once |
| Downloads with https | `CONFIG_MBEDTLS_PSA_STATIC_KEY_SLOTS=n`. Otherwise, the firmware always reserves RAM for the keys, for example 38 KB |
| The [remote control](../../using/RemoteControl.md#nuttx-and-zephyr) | `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT=24` for the 2 clients of the default, and 5 more for each other one |

Then build your application as usual.

The simulator, `native_sim`, needs two changes, which the samples also have: a [larger storage partition](ZephyrConfiguration.md#storage), and `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=10485760`, because its `malloc()` only has 16 KB. If you have added a file for the partition, build with `-p always` once, so that `west` finds it.

## Use Ocre from your application

Include `<ocre/ocre.h>`, and call the functions of the library. [Ocre Library](OcreLibrary.md#a-first-container) explains them. They are the same on all the systems.

The `ocre` command line is also a part of the module, for the [monolithic mode](../../using/modes/monolithic.md). [Below](#the-ocre-command) is how to add it.

The build can put [images](OcreLibrary.md#images) into the storage partition, with these [variables](../Zephyr.md#build-time-variables). Or your application gets them from a registry with `ocre_context_pull_image()`, or from a file with `ocre_context_load_image()`. For the first one, also link `OcrePull`.

## The ocre command

The [`ocre` command](../../using/modes/monolithic.md) of the Zephyr shell has two parts, as on Linux and NuttX. A thread of your application is the server: it has the context with the containers. The command only sends requests to it. So a command that waits, such as `ocre wait`, never blocks the other shells, and your application can use the same context.

1. Enable `CONFIG_OCRE_SHELL=y`, and link your application to `OcreShell`, in addition to `OcreCore`. Also increase the limits of Zephyr, because the server and its commands need more than the defaults. This is enough for 4 containers and 4 commands at the same time. Containers with files or with virtual files need more:

   ```text
   CONFIG_SHELL=y
   CONFIG_OCRE_SHELL=y
   CONFIG_SHELL_STACK_SIZE=8192
   CONFIG_POSIX_THREAD_THREADS_MAX=10
   CONFIG_MAX_PTHREAD_MUTEX_COUNT=16
   CONFIG_MAX_PTHREAD_COND_COUNT=8
   CONFIG_HEAP_MEM_POOL_SIZE=81920
   CONFIG_ZVFS_OPEN_MAX=54
   ```

   Otherwise, already the first `ocre run` can fail with `Not enough space`. [Limits](ZephyrConfiguration.md#limits) explains each number.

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

   `ocre_shell_zephyr_serve()` does not return. The shell of Zephyr starts before `main()`, so the [firmware](../samples/firmware.md) sample calls `ocre_shell_zephyr_listen()` earlier, in a function for `SYS_INIT()`. Then a command that is typed too early waits, and does not fail.

The server also starts the containers that [have to run after a restart](ContainerLifetime.md#containers-after-a-restart), so do not call `ocre_context_start_at_boot()` yourself. What each command needs is in [Limits](ZephyrConfiguration.md#limits).

## Certificates for https

To download images from a registry or another server with https, the application needs `CONFIG_OCRE_DOWNLOAD_HTTPS=y`, and the certificates of the authorities that you trust. If they never change, [give them to the build](ZephyrConfiguration.md#trusted-certificates).

If the application gets them while it runs, for example from a file, add them with the security tag `CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG`:

```c
#include <zephyr/net/tls_credentials.h>

/* One or more certificates in the PEM format, with the null character at the end */
static const char ca[] = "-----BEGIN CERTIFICATE-----\n...";

int rc = tls_credential_add(CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG, TLS_CREDENTIAL_CA_CERTIFICATE, ca, sizeof(ca));
```

Zephyr does not copy them, so they must stay in memory. Do this before the first download: then Ocre does not use the ones from the build. To replace them later, first call `tls_credential_delete()` with the same tag and type.

If your workspace does not use the `west.yml` of Ocre, make sure that it has the modules `mbedtls`, `tf-psa-crypto` and `tf-psa-crypto-drivers`.

## More information

- [Building for Zephyr](../Zephyr.md)
- [Configuration for Zephyr](ZephyrConfiguration.md): the options that your application needs
- [Add a Zephyr board](../boards/AddZephyrBoard.md)
