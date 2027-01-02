<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# firmware

This sample is a complete firmware for NuttX or Zephyr, and a starting point for your own: one file that you flash to a board, with the system, Ocre, and the `ocre` command in the shell.

There are three ways to get it: the [firmware of a release](#the-firmware-of-a-release), which is ready to flash, or your own build for [NuttX](#nuttx) or for [Zephyr](#zephyr). After that, [it is used in the same way](#using-the-ocre-command) on both systems.

| | NuttX | Zephyr |
|---|-------|--------|
| Source | `src/samples/firmware/nuttx` | `src/samples/firmware/zephyr` |
| Boards | [These ones](../Nuttx.md#boards), or [add yours](../boards/AddNuttxBoard.md) | [These ones](../Zephyr.md#boards), or [add yours](../boards/AddZephyrBoard.md) |
| [Mode of Ocre](../../using/modes/monolithic.md) | [Monolithic](../../using/modes/monolithic.md#on-nuttx): `ocred`, which the firmware starts, has the containers | [Monolithic](../../using/modes/monolithic.md#on-zephyr): a thread of the firmware has the containers |
| Where the [images](../../using/Images.md) are | In `/data/ocre` | In `/lfs/ocre` |

No image is preloaded by default. Choose them when you build it, for [NuttX](#images-for-nuttx) or for [Zephyr](#images-for-zephyr).

This sample has almost all the features of Ocre that the board can use. You can [leave out](#leave-out-a-feature) the ones that you do not want, and [switch on](#features-that-are-off) the other ones.

On Linux, there is no firmware. Use the [daemon](../../using/modes/daemon.md) or [daemonless](../../using/modes/daemonless.md).

[Flash and memory](../FlashAndMemory.md) has how much it needs on each board.

## The firmware of a release

Each [release](https://github.com/project-ocre/ocre-runtime/releases) of Ocre has this sample ready to flash, in one `.zip` file for each system and board: `ocre-firmware-VERSION-SYSTEM-BOARD.zip`. Its `README.txt` explains how to flash it.

The one for the [B-U585I-IOT02A](../boards/zephyr/b_u585i_iot02a.md) cannot run containers. This board has no network without an Ethernet shield, so the firmware cannot get images. It only shows that Ocre starts on your board. [Build your own](../boards/zephyr/b_u585i_iot02a.md#build), with images in it or for your shield.

It is the same firmware as the one that you build, without images, and with the same [features](#leave-out-a-feature). The only difference is that it trusts these certificate authorities, so that `ocre pull` works with the usual registries:

| Authority | Certificates | For example, who uses it |
|-----------|--------------|--------------------------|
| Let's Encrypt | ISRG Root X1 and X2 | GitHub releases, Cloudflare, and many small servers |
| Sectigo | Public Server Authentication Root E46 and R46 | `github.com`, GitLab |
| DigiCert | Global Root G2 and G3 | Microsoft Azure, and many companies |
| Google | GTS Root R1 and R4 | Google Cloud, Cloudflare |
| Amazon | Root CA 1 and 3 | S3, CloudFront |
| GlobalSign | Root R46 | Many companies |
| Microsoft | RSA and ECC Root Certificate Authority 2017 | Azure |

The list is in `src/samples/firmware/certificates.conf`. It is not the complete one of a browser, which has about 150 authorities, because each download reads all of them into the RAM:

| Trusted | Flash | Heap during a download |
|---------|-------|------------------------|
| Two, as for [`ghcr.io`](../boards/zephyr/pico_plus2_w.md#download-from-a-registry) | 3 KB | 4 to 6 KB |
| The list of the release | 17 KB | 26 to 29 KB |
| The complete list of Mozilla | 222 KB | 326 KB or more |

This is only for the certificates, and was measured with the two versions of Mbed TLS that NuttX and Zephyr use, on a 32-bit Arm processor. [NuttX](../application/NuttxConfiguration.md#downloads-with-https) and [Zephyr](../application/ZephyrConfiguration.md#downloads-with-https) have what https needs apart from this.

If your server has a certificate from another authority, or if you want to trust fewer, build the firmware with your own list, for [NuttX](#https-with-nuttx) or for [Zephyr](#https-with-zephyr). To build it with the list of the release, use this with NuttX, from the root of the repository:

```sh
src/samples/firmware/nuttx/build.sh $(sed -n 's|^/|-t /|p' src/samples/firmware/certificates.conf) esp32s3-devkit
```

And this with Zephyr:

```sh
CERTIFICATES=$(grep '^/' src/samples/firmware/certificates.conf | paste -s -d ';' -)
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- "-DOCRE_HTTPS_CA_FILES=$CERTIFICATES"
```

The files are in the Devcontainers. The build fails if one of them is missing. For the simulator and QEMU, this list is the default.

## Leave out a feature

A firmware without a feature needs less flash, and nobody can use it. For NuttX, write the line into a file, and give the file to the script with `-c`. For Zephyr, add the option to the end of the command that builds it, after `--`:

| Feature | NuttX | Zephyr |
|---------|-------|--------|
| [Remote control](../../using/RemoteControl.md#nuttx-and-zephyr), which only listens if you have created a file with keys | `# CONFIG_OCRE_REMOTE is not set` | `-DCONFIG_OCRE_REMOTE=n` |
| The registers of the device, with the driver [`mmio`](../../using/vfs/drivers/mmio.md) | `# CONFIG_OCRE_VFS_MMIO is not set` | `-DCONFIG_OCRE_VFS_MMIO=n` |
| UDP in the driver [`net`](../../using/vfs/drivers/net.md#udp-on-nuttx-and-zephyr) | `# CONFIG_OCRE_VFS_NET_UDP is not set` | `-DCONFIG_OCRE_VFS_NET_UDP=n` |
| [SSH](../../using/RemoteShell.md) | [Without SSH](#without-ssh) | [Two options](#shells-of-zephyr) |

**With `mmio`, everybody who can create containers can control the whole chip.** All the addresses are allowed, also some that can break the board for good. Read about the [security](../../using/vfs/drivers/mmio.md#security) of this driver, which also explains how to allow fewer addresses. If you do not trust everybody with a shell on the device, or with a key for the remote control, leave it out.

[Flash and memory](../FlashAndMemory.md#what-each-part-needs) has what some of them need.

## Features that are off

| Feature | Why it is off | How to switch it on |
|---------|---------------|---------------------|
| [Memory shared](../../containers/WritingContainers.md#shared-heap) between containers | No sample needs it. A container that asks for it is not created | In the same way as above: `CONFIG_OCRE_SHARED_HEAP=y` for NuttX, and `-DCONFIG_OCRE_SHARED_HEAP=y` for Zephyr |
| [Refuse images without a signature](../../using/SignedImages.md#only-run-signed-images) | You have to choose the keys | With the keys, as its page explains |
| [AOT images](../../containers/WritingContainers.md#aot-images), on NuttX and on the ESP32-S3 | It was not tested on NuttX, and does not work on this chip | For NuttX, `CONFIG_OCRE_WAMR_AOT=y`, as above |

## NuttX

The firmware has the [`ocred` and `ocre`](../../using/modes/monolithic.md#on-nuttx) programs. At the start, it mounts the flash in `/data`, starts `ocred`, [loads the images](#images-for-nuttx) that you have chosen, and then starts the shell.

### Build it for NuttX

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary tools for NuttX described in the [Building for NuttX](../Nuttx.md#tools) guide.

Build the firmware, from the root of the repository, with:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world -i cat pimoroni-pico-plus-2-w
```

The last argument is the board. The [supported ones](../Nuttx.md#boards) have a file in the directory `boards`, and the page of each one has what is special for it. For another one, [use `-c`](../boards/AddNuttxBoard.md#board-specific-configuration). The result is in `build/firmware`. To use another directory than `build`, for example one for each board, add it at the end.

| Option | What it does |
|--------|--------------|
| `-i IMAGE` | Puts an [image](#images-for-nuttx) in the firmware |
| `-t FILE` | Trusts the certificates in a file, for [downloads with https](#https-with-nuttx). The simulator and QEMU do not need it |
| `-c FILE` | Adds options of NuttX, one in each line, as in `CONFIG_OCRE_MAX_COMMANDS=16`. If one is there more than once, the last one is used |
| `-a DIR` | Adds your own applications to the firmware. The directory is like the one of the NuttX applications: for example, it has `examples/my_app`. Enable their options with `-c` |

All of them can be used several times. The build fails if NuttX does not accept one of the options.

The [mini](mini.md#nuttx) and [demo](demo.md#nuttx) samples are built with this script too. Their firmware has no `ocred`, because their program uses the Ocre Library itself: with `# CONFIG_SYSTEM_OCRE_DAEMON is not set`, the firmware only mounts the flash, loads the images, and starts the shell.

### Flash it with NuttX

This is different for each board:

| Board | How |
|-------|-----|
| [Pico Plus 2 W](../boards/nuttx/pico_plus2_w.md#flash) | Copy `build/firmware/nuttx.uf2` to its USB disk, or use a debug probe |
| [ESP32-S3-DevKitC-1](../boards/nuttx/esp32s3_devkitc.md#flash) | Write `build/firmware/nuttx.bin` with `esptool` |
| [Simulator](../boards/nuttx/simulator.md#start) and [QEMU](../boards/nuttx/qemu.md#start) | Nothing to flash: start `build/firmware/nuttx` |

The images are a part of the firmware, so there is nothing else to flash.

If you update the firmware in this way, the images, volumes and containers in `/data` stay. The page of the [Pico Plus 2 W](../boards/nuttx/pico_plus2_w.md#flash) explains how to remove all of them.

### Images for NuttX

The option `-i` of the script puts an image in the firmware. It is the name of an example from ocre-sdk, or the path of a `.tar` file, which [`ocre-image`](../../containers/BuildingImages.md#convert-a-compiled-wasm-file) makes. For example, we could do:

```sh
src/samples/firmware/nuttx/build.sh -i webserver -i filesystem -i /absolute/path/to/image1.tar pimoroni-pico-plus-2-w
```

When the firmware starts, it loads the images, as `ocre load` does, into the [state information](../../how-it-works/StateInformation.md) directory in the flash, if there is none with the same name. The ones from ocre-sdk have the name of the example, such as `webserver`. So to replace one that has changed, first remove the old one with `ocre image rm`, and restart the device.

[Building for NuttX](../Nuttx.md#build-options) has all the options of the build.

### https with NuttX

The downloads always support http. For https, which almost all the registries need, the firmware needs `CONFIG_OCRE_DOWNLOAD_HTTPS`, which is enabled for all the boards of this sample, and the certificates of the authorities that you trust. Without them, all the downloads with https fail.

- **For the simulator and QEMU,** you do not have to choose any. The build takes the [list of a release](#the-firmware-of-a-release), without the files that your computer does not have, and says it at its end. If you choose some, it only takes yours.
- **For a real board,** choose them, because each one needs memory during a download.

For example, for a server with a certificate from Let's Encrypt, download [its root certificates](https://letsencrypt.org/certificates/), and add them when you build it:

```sh
src/samples/firmware/nuttx/build.sh -t /absolute/path/isrgrootx1.pem -t /absolute/path/isrg-root-x2.pem esp32s3-devkit
```

[Configuration for NuttX](../application/NuttxConfiguration.md#downloads-with-https) explains this, and what it costs.

### Shells of NuttX

The shell is in the console of the board. The `ocre` command works in all the shells of NuttX, for example in the console and with SSH at the same time. [Ctrl-C](../../using/modes/monolithic.md#ctrl-c-and-ctrl-d) kills a container that is not detached. The input and the output of a command can also be [files and pipes](../../using/modes/monolithic.md#files-and-pipes).

### SSH with NuttX

The firmware has an SSH server, for the shell over the network. The firmware of a release has it too. There is no user in it, so nobody can log in until you create one in the serial console. You also start the server yourself. [SSH](../../using/RemoteShell.md#nuttx) explains how to do both.

#### Without SSH

The server needs about 175 KB of flash, and [memory](../application/NuttxConfiguration.md#ssh) while it runs. If you do not want it in the firmware, write this line in a file, and give the file to the script with `-c`:

```text
# CONFIG_NETUTILS_DROPBEAR is not set
```

## Zephyr

The `ocre` command is a part of the firmware. At the start, Zephyr mounts the storage partition in `/lfs`, and then Ocre loads the containers, and the shell starts.

### Build it for Zephyr

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Building for Zephyr](../Zephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build the firmware image, from the root of the repository, with:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr/ -- -DCONFIG_OCRE_MERGE_HEX=y "-DOCRE_SDK_PRELOADED_IMAGES=hello-world;cat"
```

`OCRE_SDK_PRELOADED_IMAGES` is the list of images from ocre-sdk to preload. Without it, there are none. There are [more ways to choose them](#images-for-zephyr).

You can also replace `pico_plus2/rp2350b/m33_0/w` with another [board](../Zephyr.md#boards). The page of each board has what is special for it.

### Flash it with Zephyr

The preloaded images are in the storage partition, in `/lfs/ocre`. `west flash` alone only writes the firmware, so there are no images then.

The first time, flash the file with both, as [merged.hex](../Zephyr.md#mergedhex) explains:

```sh
west flash --hex-file build/zephyr/merged.hex
```

For the ESP32-S3, use `west flash --bin-file build/zephyr/merged.bin`. The Pico Plus 2 W needs [a debug probe](../boards/zephyr/pico_plus2_w.md#with-a-debug-probe) for this.

After this, `west flash` is enough. Without preloaded images, flash only the firmware, and download the images with `ocre pull`.

If you update the firmware without its storage partition, for example with `west flash`, the containers stay. `merged.hex` replaces the storage partition, so then all the containers are gone.

### Images for Zephyr

Choose the images with these variables. Both can be used together:

- `OCRE_PRELOADED_IMAGES`: the absolute paths of `.tar` files, which [`ocre-image`](../../containers/BuildingImages.md#convert-a-compiled-wasm-file) makes
- `OCRE_SDK_PRELOADED_IMAGES`: the names of examples from ocre-sdk. The images get the same names, such as `webserver`

For example:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr/ -- -DCONFIG_OCRE_MERGE_HEX=y "-DOCRE_SDK_PRELOADED_IMAGES=webserver;filesystem" "-DOCRE_PRELOADED_IMAGES=/absolute/path/to/image1.tar;/absolute/path/to/image2.tar"
```

Note the `--` is required for west to pass these arguments to CMake and the `"` are required because we have `;` in the lists.

They are then in the [state information](../../how-it-works/StateInformation.md) directory.

[Building for Zephyr](../Zephyr.md#build-options) has all the options of the build.

### https with Zephyr

The downloads always support http. For https, which almost all the registries need, the firmware needs `CONFIG_OCRE_DOWNLOAD_HTTPS`, which is enabled for all the boards of this sample, and the certificates of the authorities that you trust. Without them, all the downloads with https fail.

- **For the simulator and QEMU,** you do not have to choose any. The build takes the [list of a release](#the-firmware-of-a-release), without the files that your computer does not have, and says it after the configuration. If you choose some, it only takes yours.
- **For a real board,** choose them, because each one needs memory during a download.

For example, for a server with a certificate from Let's Encrypt, download [its root certificates](https://letsencrypt.org/certificates/), and add them when you build it:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr/ -- "-DOCRE_HTTPS_CA_FILES=/absolute/path/isrgrootx1.pem;/absolute/path/isrg-root-x2.pem"
```

[Configuration for Zephyr](../application/ZephyrConfiguration.md#downloads-with-https) explains this, and what it costs.

### Shells of Zephyr

The shell is in the console of the board. The `ocre` command works in all the shells of Zephyr, for example in the console and with SSH at the same time, and also with the shell commands of MCUmgr. The page of the [monolithic mode](../../using/modes/monolithic.md#differences-to-the-daemon) explains what is special there.

Ocre loads the containers from the flash before the shell starts, so the shell needs longer to answer. For example, this was 3.3 seconds on the Pico Plus 2 W with eight containers, two of them with large images, and 0.9 seconds without containers.

To use the shell over the network, start the [SSH server](../../using/RemoteShell.md#zephyr). To build the firmware without it, disable these options:

```
CONFIG_SSH_SERVER=n
CONFIG_SETTINGS=n
```

## Using the ocre command

This is a short tour of the [`ocre`](../../using/cli/ocre.md) command.

This is the same on NuttX and Zephyr. The examples need the images `hello-world` and `cat`, as in the builds above.

The shell is in the console of the board, and the page of each board explains how to connect to it. There can also be more shells, for [NuttX](#shells-of-nuttx) and for [Zephyr](#shells-of-zephyr). Each command answers in the shell where it was typed, and so does a container that is not detached.

Get help:

```
ocre
```

List local images:

```
ocre image ls
```

It should display the local images:

```
NAME                DIGEST        PLATFORM     SIZE   CREATED
cat:latest          84bf32fd1ecb  wasip1/wasm  12 KB  1970-01-01
hello-world:latest  8632daf513a6  wasip1/wasm  19 KB  1970-01-01
```

If there are no images, download one, and give it [this short name](../../using/Images.md#give-a-long-name-a-short-one). This needs https in the firmware:

```
ocre pull ghcr.io/project-ocre/samples/hello-world:0.9
ocre image tag ghcr.io/project-ocre/samples/hello-world:0.9 hello-world
```

[Images](../../using/Images.md) has all the ways to get an image.

Start a container with the `hello-world` image:

```
ocre run hello-world
```

Start a background container named `my_cat` with the `cat` image, which writes what it reads. With `-i`, it can get an input:

```
ocre run -n my_cat -d -i cat
```

Connect to it, and type something:

```
ocre attach my_cat
```

While you are connected:

| Keys | What they do |
|------|--------------|
| Ctrl-X, then D | Leave, and the container keeps running |
| Ctrl-C | Kill the container |
| Ctrl-D | End the input of the container. `cat` then ends, because it has nothing more to read |

Show what it has written:

```
ocre logs my_cat
```

To also see what it writes from now on, use `ocre logs -f`. There, Ctrl-C only stops the command, and the container keeps running.

Show container statuses:

```
ocre ps
```

Kill the `my_cat` container:

```
ocre kill my_cat
```

Remove the `my_cat` container:

```
ocre rm my_cat
```

What is different from Linux is in the page of the [monolithic mode](../../using/modes/monolithic.md#differences-to-the-daemon).

## After a restart of the device

The containers are still there, except for the ones that were created with `--rm`. The ones with the [restart policy](../../using/cli/ocre.md#start-at-boot) `always` start again, and the ones with `unless-stopped` too, unless you have stopped them. All the others are shown as `CREATED`, and you can start them. The [logs and the exit codes](../../using/cli/ocre.md#start-at-boot) are lost.

The containers start 5 seconds after Ocre. If a container resets the device each time that it runs, you have this time to remove it:

```
ocre rm my_container
```

Change the time with `CONFIG_OCRE_START_DELAY`. With 0, they start immediately. With `CONFIG_OCRE_KEEP_CONTAINERS=n`, there are no containers after a restart.

The flash is only written when you create, remove, start or stop a container. [What is written to the flash](../application/ContainerLifetime.md#what-is-written-to-the-flash) has the details.

The containers also stay if you update the firmware, unless you replace their storage. If the new firmware cannot run one of them, because an option is missing, it is shown as `ERROR`, and the reason is in the console of NuttX, or in the log of Zephyr. It works again with a firmware that has the option, or you can remove it.

**The settings of the containers are in the flash, and they are not encrypted.** This includes the environment variables. Whoever has the device can read them, so be careful with passwords and keys.

With NuttX, it is the same if only `ocred` is [stopped and started again](../../using/modes/monolithic.md#after-a-restart).
