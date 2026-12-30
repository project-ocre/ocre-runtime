<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Zephyr application

This page shows how to add the [Ocre Library](OcreLibrary.md) to an application for Zephyr, with or without the `ocre` command. The same page for the other systems is the one for [Linux](CustomLinuxApplication.md) and for [NuttX](CustomNuttxApplication.md).

## Add Ocre to the build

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

Your application calls the functions of the Ocre Library, so the build system of Zephyr has to link it to your application. Edit `CMakeLists.txt` of your application and add:

```cmake
target_link_libraries(app
    PUBLIC
    OcreCore
)
```

The configuration of your application needs at least `CONFIG_OCRE=y`, larger stacks, and a storage partition for the images. [Configuration for Zephyr](ZephyrConfiguration.md) has the options to start from, and what each feature needs.

Then build your application as usual.

## Use Ocre from your application

Include `<ocre/ocre.h>`, and call the functions of the library. [Ocre Library](OcreLibrary.md#a-first-container) explains them. They are the same on all the systems.

The `ocre` command line is also a part of the module, for the [monolithic mode](../../using/modes/monolithic.md). [Below](#the-ocre-command) is how to add it.

The build can put [images](OcreLibrary.md#images) into the storage partition, with these [variables](../../contributing/BuildSystemZephyr.md#build-time-variables). Or your application gets them from a file or its own memory with `ocre_context_load_image()`, or from a web server with `ocre_context_download_image()`. For the second one, also link `OcrePull`.

## The ocre command

The [`ocre` command](../../using/modes/monolithic.md) of the Zephyr shell has two parts, as on Linux and NuttX. A thread of your application is the server: it has the context with the containers. The command only sends requests to it. So a command that waits, such as `ocre wait`, never blocks the other shells, and your application can use the same context.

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

   `ocre_shell_zephyr_serve()` does not return. The shell of Zephyr starts before `main()`, so the [firmware](../samples/firmware.md) sample calls `ocre_shell_zephyr_listen()` earlier, in a function for `SYS_INIT()`. Then a command that is typed too early waits, and does not fail.

The server also starts the containers that [have to run after a restart](ContainerLifetime.md#containers-after-a-restart), so do not call `ocre_context_start_at_boot()` yourself. What each command needs is in [Limits](ZephyrConfiguration.md#limits).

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

## More information

- [Building for Zephyr](../Zephyr.md)
- [Configuration for Zephyr](ZephyrConfiguration.md): the options that your application needs
- [Add a Zephyr board](../boards/AddZephyrBoard.md)
- [Zephyr build system](../../contributing/BuildSystemZephyr.md)
