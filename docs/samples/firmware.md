<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Firmware

This sample is a complete firmware for Zephyr or [NuttX](#nuttx), and a starting point for your own. The containers run in it, and are managed with the `ocre` command in the shell of the system, described in the [Ocre CLI](../cli/commands.md) documentation. Most of this page is about Zephyr.

To try it without a build, use the [firmware of a release](#the-firmware-of-a-release).

No image is preloaded by default. Choose them [when you build it](#building).

On Linux, use the [daemon](../programs/daemon.md) or the [daemonless](../programs/daemonless.md) program instead.

## The firmware of a release

Each [release](https://github.com/project-ocre/ocre-runtime/releases) of Ocre has this sample ready to flash, in one `.zip` file for each system and board: `ocre-firmware-VERSION-SYSTEM-BOARD.zip`. Its `README.txt` explains how to flash it.

It is the same firmware as the one that you build, without images. The only difference is that it trusts these certificate authorities, so that `ocre pull` works with [https](#downloads-with-https):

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
| Two, as for [GitHub](../boards/zephyr/pico_plus2.md#download-from-github) | 3 KB | 4 to 6 KB |
| The list of the release | 17 KB | 26 to 29 KB |
| The complete list of Mozilla | 222 KB | 326 KB or more |

This is only for the certificates, and was measured with the two versions of Mbed TLS that Zephyr and NuttX use, on a 32-bit Arm processor. [Zephyr](../ZephyrConfiguration.md#downloads-with-https) and [NuttX](../GetStartedNuttx.md#downloads-with-https) have what https needs apart from this.

If your server has a certificate from another authority, or if you want to trust fewer, build the firmware with [your own list](#downloads-with-https). To build it with the list of the release, use this with Zephyr, from the root of the repository:

```sh
CERTIFICATES=$(grep '^/' src/samples/firmware/certificates.conf | paste -s -d ';' -)
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr -- "-DOCRE_HTTPS_CA_FILES=$CERTIFICATES"
```

And this with NuttX:

```sh
src/samples/firmware/nuttx/build.sh $(sed -n 's|^/|-t /|p' src/samples/firmware/certificates.conf) esp32s3-devkit
```

The files are in the Devcontainers. The build fails if one of them is missing.

## Building

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Get Started with Zephyr](../GetStartedZephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build the firmware image, from the root of the repository, with:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/ -- "-DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm;cat.wasm"
```

`OCRE_SDK_PRELOADED_IMAGES` is the list of images from ocre-sdk to preload. Without it, there are none. Check [Customization](#customization) for more options.

You can also replace `b_u585i_iot02a` with another [board](../GetStartedZephyr.md#general-instructions). The page of each board has what is special for it.

## Flashing

This sample will load the container images from the state information directory,
which in Zephyr is `/lfs/ocre` by default. This directory could have an `images`
subdirectory preloaded with images. Additional images can be pulled with `ocre pull` command.

If we just use `west flash` here, it will flash the main app partition, but if the
images are not in the filesystem, there will be no preloaded images.

As part of the build artifacts, on supported platforms, is `merged.hex` which is
a hex file providing the application and the storage_partition with the state information data with the preloaded images for the sample.

To flash this hex, use a command like:

```sh
west flash --hex-file build/zephyr/merged.hex
```

For the `esp32s3_devkitc`, the file is `merged.bin`:

```sh
west flash --bin-file build/zephyr/merged.bin
```

Note that the `--hex-file` option might be different depending on your runner,
and the `merged.hex` file might not have been built for your board because of
missing configuration.
Check the [Zephyr build system](../BuildSystemZephyr.md) document for more information.

Depending on the size, it might take a long time to flash it.
For this reason we recommend doing this the first time, so it will preload the images,
and for subsequent development and flashing of Ocre, we can then just do:

```sh
west flash
```

which should not erase the storage partition.

If you monitor the UART or console from your Zephyr board, you should get the execution output.

If it is not possible to flash the storage_partition with west, as a workaround,
it is possible to flash only the firmware with `west flash`, and then use `ocre pull` to populate the images
directory.

## Using the ocre command

Quick usage of the `ocre` command is described below. Detailed usage information can be found on the [Ocre CLI](../cli/commands.md) documentation.

It works in all the shells of Zephyr, for example in the console and with telnet at the same time, and also with the shell commands of MCUmgr. Each command answers in the shell where it was typed, and so does a container that is not detached. While one runs, that shell cannot be used for anything else. If it does not end, use `ocre kill` in another shell.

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
SHA-256									                                          SIZE	NAME
84bf32fd1ecb00878fc8e5d591bd4dddef404090f9d53ec987cb549d73b0a0c2	10071	cat.wasm
8632daf513a69b88809b6cec501cc80f56c473719799c03d66998ff1572e8f0f	17032	hello-world.wasm
```

If there are no images, before you proceed, you can use `ocre pull` to populate the images.
Check the Ocre SDK and [Ocre CLI](../cli/commands.md) documentation for details.

Start a container with the `hello-world.wasm` image:

```
ocre run hello-world.wasm
```

Start a background container named `my_cat` with the `cat.wasm` image, which writes what it reads. With `-i`, it can get an input:

```
ocre run -n my_cat -d -i cat.wasm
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

Please, refer to [Ocre CLI](../cli/commands.md) documentation and help messages for details. [ocre in a firmware](../cli/firmware.md) has what is different from Linux.

## After a restart of the device

The containers are still there, except for the ones that were created with `--rm`. The ones with the [restart policy](../cli/commands.md#start-at-boot) `always` start again, and the ones with `unless-stopped` too, unless you have stopped them. All the others are shown as `CREATED`, and you can start them. The [logs and the exit codes](../cli/commands.md#start-at-boot) are lost.

The containers start 5 seconds after the shell. If a container resets the device each time that it runs, you have this time to remove it:

```
ocre rm my_container
```

The firmware loads the containers from the flash before the shell starts, so the shell needs longer to answer. For example, this was 3.3 seconds on the Pico Plus 2 W with eight containers, two of them with large images, and 0.9 seconds without containers.

Change the time with `CONFIG_OCRE_START_DELAY`. With 0, they start immediately. With `CONFIG_OCRE_KEEP_CONTAINERS=n`, there are no containers after a restart.

If you update the firmware without its storage partition, for example with `west flash`, the containers stay. If the new firmware cannot run one of them, because an option is missing, it is shown as `ERROR`, and the reason is in the log of Zephyr. It works again with a firmware that has the option, or you can remove it. `merged.hex` replaces the storage partition, so then all the containers are gone.

**The settings of the containers are in the flash, and they are not encrypted.** This includes the environment variables. Who has the device can read them, so be careful with passwords and keys.

## Downloads with https

`ocre pull` supports http. For https, the firmware needs `CONFIG_OCRE_DOWNLOAD_HTTPS`, which is enabled for `b_u585i_iot02a`, the Pico Plus 2 W and the ESP32-S3, and the certificates of the authorities that you trust. Without them, all the downloads with https fail. For example, for a server with a certificate from Let's Encrypt, download [its root certificates](https://letsencrypt.org/certificates/), and add them when you build it:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/ -- "-DOCRE_HTTPS_CA_FILES=/absolute/path/isrgrootx1.pem;/absolute/path/isrg-root-x2.pem"
```

[Configuration for Zephyr](../ZephyrConfiguration.md#downloads-with-https) explains this, and what it costs.

## Telnet

To use the shell over the network, enable telnet in Zephyr. It has no password and no encryption, so only do this in a network that you trust:

```
CONFIG_SHELL_BACKEND_TELNET=y
CONFIG_SHELL_TELNET_SUPPORT_COMMAND=y
```

Without `CONFIG_SHELL_TELNET_SUPPORT_COMMAND`, only complete lines are sent, so it is not possible to leave `ocre attach`. The standard port is 23. If you choose another one with `CONFIG_SHELL_TELNET_PORT`, most telnet clients need a minus sign before it to send each key immediately, for example `telnet 192.168.1.10 -2323`.

Zephyr only accepts one telnet connection at the same time. If it is lost while it was attached to a container, the next one continues there.

## Customization

It is possible to customize the preloaded containers in the [state information](../StateInformation.md) directory through the following variables.

- `OCRE_PRELOADED_IMAGES`: List of absolute paths of images to be added to the state information directory.
- `OCRE_SDK_PRELOADED_IMAGES`: List of ocre-sdk submodule target images to be added to the state information directory.

Note that for `OCRE_PRELOADED_IMAGES` the path to the container files must be absolute. And `OCRE_SDK_PRELOADED_IMAGES` list targets for the ocre-sdk build that should be added to the state information directory. Both variables can be included. For example, we could do:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/ -- "-DOCRE_SDK_PRELOADED_IMAGES=webserver.wasm;filesystem.wasm" "-DOCRE_PRELOADED_IMAGES=/absolute/path/to/image1.wasm;/absolute/path/to/image2.wasm"
```

Note the `--` is required for west to pass these arguments to CMake and the `"` are required because we have `;` in the lists.

And these containers will be added to the state information directory.

For more information about build customization, please refer to the [Zephyr Build System](../BuildSystemZephyr.md) documentation.

## NuttX

The firmware for NuttX is in `src/samples/firmware/nuttx`. It has the [`ocred` and `ocre`](../programs/nuttx.md) programs. At the start, it mounts the flash in `/data`, writes the images that you have chosen, starts `ocred`, and then the shell.

Use the [tools for NuttX](../GetStartedNuttx.md#tools). From the root of the repository:

```sh
src/samples/firmware/nuttx/build.sh -i hello-world pimoroni-pico-plus-2-w
```

The last argument is the board. The [supported ones](../GetStartedNuttx.md#boards) have a file in the directory `boards`. The result is in `build/firmware`. To use another directory than `build`, for example one for each board, add it at the end.

| Option | What it does |
|--------|--------------|
| `-i IMAGE` | Puts an image in the firmware: the name of one from ocre-sdk, such as `hello-world`, or the path of a file. When the firmware starts, it copies the image to the flash, if there is none with the same name |
| `-t FILE` | Trusts the certificates in a file, for [downloads with https](../GetStartedNuttx.md#downloads-with-https) |
| `-c FILE` | Adds options of NuttX, one in each line, as in `CONFIG_OCRE_WAMR_AOT=y`. If one is there more than once, the last one is used |
| `-a DIR` | Adds your own applications to the firmware. The directory is like the one of the NuttX applications: for example, it has `examples/my_app`. Enable their options with `-c` |

All of them can be used several times. The build fails if NuttX does not accept one of the options.

With `-c`, the board can also be any other one of NuttX. The file needs what the ones in `boards` have: a line with the configuration of NuttX to start from, such as `# NuttX configuration: wifi`, the network, and where to store the images:

| Option | What it is |
|--------|------------|
| `CONFIG_OCRE_FIRMWARE_FILESYSTEM` | The file system to mount, such as `littlefs`. Without it, the board has to do it |
| `CONFIG_OCRE_FIRMWARE_DEVICE` | Where it is, such as `/dev/rpflash` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_OPTIONS` | Its options, such as `autoformat` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_POINT` | By default, `/data` |
| `CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE` | In bytes. Use a part of the RAM as if it were a flash, for a board without one |
| `CONFIG_OCRE_FIRMWARE_FLASH_FILE` | Only for the simulator: the [file](../boards/nuttx/simulator_and_qemu.md#keep-the-flash) with the content of the flash |
