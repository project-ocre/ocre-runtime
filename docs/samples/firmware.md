<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Firmware

This sample is a complete firmware for Zephyr or [NuttX](#nuttx), and a starting point for your own. The containers run in it, and are managed with the `ocre` command in the shell of the system, described in the [Ocre CLI](../OcreCli.md) documentation. Most of this page is about Zephyr.

No image is preloaded by default. Choose them [when you build it](#building).

On Linux, use the [daemon](../programs/daemon.md) or the [daemonless](../programs/daemonless.md) program instead.

## Building

Make sure you are using the [Devcontainer](../Devcontainers.md) or have the necessary
tools for Zephyr described in the [Get Started with Zephyr](../GetStartedZephyr.md) guide.

You should have done at least the `west init` and `west update` commands to proceed.

Build the firmware image with:

```sh
west build -p always -b b_u585i_iot02a src/samples/firmware/zephyr/ -- "-DOCRE_SDK_PRELOADED_IMAGES=hello-world.wasm;blinky.wasm"
```

`OCRE_SDK_PRELOADED_IMAGES` is the list of images from ocre-sdk to preload. Without it, there are none. Check [Customization](#customization) for more options.

You can also replace `b_u585i_iot02a` with another board.

## Flashing

This sample will load the container images from the state information directory,
which in Zephyr is `/lfs/ocre` by default. This directory could have a `images`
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
it is possible to use `ocre pull` to populate the images
directory, and then flash just this demo with the command above.

## Using the ocre command

Quick usage of the `ocre` command is described below. Detailed usage information can be found on the [Ocre CLI](../OcreCli.md) documentation.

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
d9d2984172d74b157cbcd27ff53ce5b5e07c1b8f9aa06facd16a59f66ddd0afb	22772	blinky.wasm
fdeffaf2240bd6b3541fccbb5974c72f03cbf4bdd0970ea7e0a5647f08b7b50a	58601	filesystem-full.wasm
a8042be335fd733ecf4c48b76e6c00a43b274ad9b0d9a6d3c662c5f0c36d4a40	41545	filesystem.wasm
4a42158ff5b0a4d0a65d9cf8a3d2bb411d846434a236ca84b483e05b2f1dff99	5026	hello-world.wasm
c7b29c38bd91f67e69771fbe83db4ae84d515a6038a77ee6823ae377c55eac3c	23111	publisher.wasm
5f94ea4678c4c1ab42a3302e190ffe61c58b8db4fcf4919e1c5a576a1b8dcd3b	22944	subscriber.wasm
496ab513d6b1b586f846834fd8d17e0360c053bc614f2c2418ef84a87fbcd384	98082	webserver-complex.wasm
0a8cd55cb93c995d71500381c11bab1f2536c66282b8cab324b42c35817fba57	81647	webserver.wasm
```

If there are no images, before you proceed, you can use `ocre pull` to populate the images.
Check the Ocre SDK and [Ocre CLI](../OcreCli.md) documentation for details.

Start a container with the the `hello-world.wasm` image:

```
ocre run hello-world.wasm
```

Start a background container named `my_blinky` with the `blinky.wasm` image:

```
ocre run -n my_blinky -d -k ocre:api blinky.wasm
```

It only writes to its log. Show what it has written:

```
ocre logs my_blinky
```

Connect to it, to see what it writes from now on:

```
ocre attach my_blinky
```

While you are connected:

| Keys | What they do |
|------|--------------|
| Ctrl-X, then D | Leave, and the container keeps running |
| Ctrl-C | Kill the container |

Ctrl-C also stops `ocre logs -f`, but there the container keeps running.

Show container statuses:

```
ocre ps
```

Kill the `my_blinky` container:

```
ocre kill my_blinky
```

Remove the `my_blinky` container:

```
ocre rm my_blinky
```

Please, refer to [Ocre CLI](../OcreCli.md) documentation and help messages for details

## After a restart of the device

The containers are still there, except for the ones that were created with `--rm`. The ones with the [restart policy](../OcreCli.md#start-at-boot) `always` start again, and the ones with `unless-stopped` too, unless you have stopped them. All the others are shown as `CREATED`, and you can start them. The [logs and the exit codes](../OcreCli.md#start-at-boot) are lost.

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

- `OCRE_PRELOADED_IMAGES`: List of absolute paths images to be added to the state information directory.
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

All of them can be used several times. The build fails if NuttX does not accept one of the options.

With `-c`, the board can also be any other one of NuttX. The file needs what the ones in `boards` have: a line with the configuration of NuttX to start from, such as `# NuttX configuration: wifi`, the network, and where to store the images:

| Option | What it is |
|--------|------------|
| `CONFIG_OCRE_FIRMWARE_FILESYSTEM` | The file system to mount, such as `littlefs`. Without it, the board has to do it |
| `CONFIG_OCRE_FIRMWARE_DEVICE` | Where it is, such as `/dev/rpflash` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_OPTIONS` | Its options, such as `autoformat` |
| `CONFIG_OCRE_FIRMWARE_MOUNT_POINT` | By default, `/data` |
| `CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE` | In bytes. Use a part of the RAM as if it were a flash, for a board without one |
| `CONFIG_OCRE_FIRMWARE_FLASH_FILE` | Only for the simulator: the [file](../boards/nuttx/simulator.md#keep-the-flash) with the content of the flash |
