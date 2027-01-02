<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# NuttX application

This page shows how to add the [Ocre Library](OcreLibrary.md) to an application for NuttX, or the `ocre` command to a NuttX system that you already have. The same page for the other systems is the one for [Linux](CustomLinuxApplication.md) and for [Zephyr](CustomZephyrApplication.md).

## Add Ocre to the build

Assuming you have the [NuttX sources](https://nuttx.apache.org/docs/latest/quickstart/install.html), for example:

```sh
cd ~/nuttxspace
ls -1
```

Output includes:

```text
apps
nuttx
```

**Ocre needs a version of NuttX that is newer than the release 13.1, and our patches.** They are for one version of NuttX, so use the same one as our [build script](../Nuttx.md#the-build-script). Then get this repository, and apply the patches once:

```sh
cd ~/nuttxspace
git -C nuttx fetch https://github.com/apache/nuttx.git f9ce00c3ef591ce397af4d27e1663da659c3ebb3
git -C nuttx checkout f9ce00c3ef591ce397af4d27e1663da659c3ebb3
git -C apps fetch https://github.com/apache/nuttx-apps.git 60f23844dd763f4d5507932cc2f21899a03d0789
git -C apps checkout 60f23844dd763f4d5507932cc2f21899a03d0789
git clone --recursive https://github.com/project-ocre/ocre-runtime.git
git -C nuttx apply "$PWD"/ocre-runtime/nuttx/patches/nuttx-*.patch
git -C apps apply "$PWD"/ocre-runtime/nuttx/patches/apps-*.patch
```

With another version, `git apply` can fail, and then it changes nothing. [Changes in NuttX](../../contributing/ChangesInNuttx.md) has what each patch is for. Some of them need others, so it is easier to apply all of them.

Copy the application of Ocre to the NuttX applications, and get the sources in it. They need their own directory, because NuttX writes the objects next to the sources:

```sh
cp -r ocre-runtime/nuttx/ocre apps/system/
git clone --recursive https://github.com/project-ocre/ocre-runtime.git apps/system/ocre/ocre
```

Without the second command, the build [downloads the sources](../Nuttx.md#the-nuttx-application).

In `nuttx`, configure your board as usual. Then open the menu, and enable "Ocre container runtime" in "Application Configuration", "System Libraries and NSH Add-Ons":

```sh
make menuconfig
```

Then enable what your containers can use, such as files and the network, because [all of this is off by default](NuttxConfiguration.md#features).

"Ocre container runtime" only appears if the [options that it needs](NuttxConfiguration.md#start-from-this) are right. [Configuration for NuttX](NuttxConfiguration.md) has the options to start from, and what each feature needs.

**Do not enable "Webassembly Micro Runtime" (`CONFIG_INTERPRETERS_WAMR`) in "Interpreters".** This is the same runtime engine, but Ocre brings its own version of it. In one firmware, both would have the same functions. So if it is enabled, "Ocre container runtime" is not in the menu, and NuttX does not tell why.

Then build NuttX as usual.

## Use Ocre from your application

Include `<ocre/ocre.h>`, and call the functions of the library. There is nothing to link, because all the applications of NuttX are in one program. [Ocre Library](OcreLibrary.md#a-first-container) explains the functions, which are the same on all the systems.

An application of NuttX is a directory in `apps`, with its `Kconfig`, `Makefile` and `Make.defs`. The one of the `mini` sample is an example to start from. Its image is a part of the program. To try it, copy it, and enable `CONFIG_OCRE_MINI`:

```sh
cp -r ocre-runtime/src/samples/mini/nuttx/apps/examples/ocre_mini apps/examples/
```

Two rules are special for NuttX:

- **Only one program can use the library at a time.** So your application cannot run together with `ocred`. Disable `CONFIG_SYSTEM_OCRE_DAEMON`. If you need both, let `ocred` run the containers, and use the [client library](ClientLibrary.md#nuttx) in your application.
- The containers are threads of your application. When it ends, they end too, and their memory is not released. So call `ocre_deinitialize()` before.

The `ocre` command line needs no code: enable `CONFIG_SYSTEM_OCRE_DAEMON`, and start [`ocred &`](../../using/modes/monolithic.md#ocred) in the shell, or in the startup script of NuttX, `/etc/init.d/rcS`.

Your application gets its [images](OcreLibrary.md#images) from a registry, with `ocre_context_pull_image()`, or from a file or its own memory, with `ocre_context_load_image()`. The first one needs `CONFIG_NETUTILS_WEBCLIENT`. For most registries, it also needs the [certificates](#certificates-for-https).

## Certificates for https

To download images from a registry or another server with https, the application needs `CONFIG_OCRE_DOWNLOAD_HTTPS=y`, and the certificates of the authorities that you trust. [Give them to the build](NuttxConfiguration.md#trusted-certificates). On NuttX, an application cannot add others while it runs.

## More information

- [Building for NuttX](../Nuttx.md)
- [Configuration for NuttX](NuttxConfiguration.md): the options that your application needs
- [Add a NuttX board](../boards/AddNuttxBoard.md)
