<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Images

This page is for anyone who runs containers. It explains how to get images, what their names mean, and what to do if one is refused. The commands have all their options in the page of [`ocre`](cli/ocre.md#images).

If you know Docker or Podman, also check [what is different](DifferencesFromPodman.md). To make an image, check [Building images](../containers/BuildingImages.md).

## What an image is

An image has a WebAssembly program and its settings: the arguments, the environment, and what the program needs. It is a normal [OCI image](../containers/ImageFormat.md), so every registry can store it, such as `ghcr.io` or Docker Hub. For Ocre, it is in a file:

```sh
ocre load hello.tar
ocre run --rm hello:1.0
```

The first command [loads the image](#load-an-image-from-a-file), and the second one creates a container and runs it.

Ocre only runs WebAssembly. An image with a program for Linux, as most of the ones on Docker Hub, is [refused](#if-an-image-is-refused).

## Give a long name a short one

`ocre image tag` gives an image that is here one more name:

```sh
ocre image tag ghcr.io/user/hello:1.0 hello
ocre run hello
```

Both names are the same image, and it is stored only once. `hello` is a [local name](#full-names-and-local-names). The new name can also be a full one.

**The short name does not follow the long one.** It stays at this version. If you load a newer version with the long name, only the long name gets it. To move the short name too, type the command with `tag` again. Until then, both versions are here and need space.

The short name is only on this device. So in a script for several devices, use the long name.

## Names

```text
ghcr.io/user/hello:1.0
ghcr.io/user/hello@sha256:4f1d6c1fb1a6b7e3a5d0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f6
```

| Part | Here | Rules |
|---|---|---|
| Registry | `ghcr.io` | The name or the address of the server. It can have a port, as in `192.168.1.10:5000`. An IPv6 address has brackets: `[fe80::1]:5000` |
| Name | `user/hello` | Lowercase letters and digits, and `/`. Between them also `.`, `_`, `__` and any number of `-` |
| Tag | `1.0` | Up to 128 letters, digits, `.`, `_` and `-`. It cannot begin with `.` or `-`. Without a tag and without a digest, it is `latest` |
| Digest | `sha256:4f1d...` | Exactly this image. Then a tag has no meaning, and is ignored |

The registry and the name together can have 255 characters.

**A tag can move to another image.** The author can change what `1.0` or `latest` is. A digest always means the same content, so use it if you have to be sure what runs.

### Full names and local names

A name is a *full name* if its first part, before the first `/`, has a `.` or a `:`. Everything else is a *local name*:

| Name | What it is |
|---|---|
| `ghcr.io/user/hello:1.0` | A full name |
| `localhost:5000/hello` | A full name, because of the port |
| `hello:1.0`, `hello` | A local name |
| `user/hello:1.0` | A local name |
| `localhost/hello:1.0` | A local name. Podman gives such names to the images that it builds |

**Ocre never guesses a registry.** Docker completes `hello` to `docker.io/library/hello`, and Ocre does not:

```text
Failed to create container: There is no local image 'hello:1.0'. To download one, give the full name, such as ghcr.io/user/hello:1.0
```

This version of Ocre cannot download it, also not with the full name. [Get the image as a file](#get-an-image-from-a-registry), and load it.

For an image of Docker Hub, write the full name, such as `docker.io/user/hello:1.0`. Images without a user are in `library`: `docker.io/hello` is refused: `There is no 'docker.io/hello'. Its name is 'docker.io/library/hello'`.

If there is no image with the local name `hello:1.0`, Ocre also looks for the names that Docker and Podman use in their files: `docker.io/library/hello:1.0` and `localhost/hello:1.0`. If both are there, it does not choose: `'hello:1.0' can be 'docker.io/library/hello:1.0' or 'localhost/hello:1.0'. Write the complete name`.

### Use a digest

Each command that takes an image which is already here also takes its digest, as `sha256:` and at least the first 12 digits. This is the only way for an image that has no name anymore:

```sh
ocre image inspect sha256:4f1d6c1fb1a6
```

So `sha256` cannot be a local name.

## Get an image from a registry

This version of Ocre cannot download from a registry. Use a program that can write the image to a file, such as [skopeo](https://github.com/containers/skopeo), and then [load the file](#load-an-image-from-a-file):

```sh
skopeo copy --override-os wasip1 --override-arch wasm --preserve-digests \
    docker://ghcr.io/user/hello:1.0 oci-archive:hello.tar:ghcr.io/user/hello:1.0
ocre load hello.tar
```

The two `--override` options choose the program for WebAssembly if the image has several [platforms](../containers/ImageFormat.md#platform). For a private image, log in with `skopeo login` first.

## Load an image from a file

```sh
ocre load hello.tar
```

```text
Loaded ghcr.io/user/hello:1.0
```

The file is a tar file with the image layout of OCI. These programs make one:

| Program | Command |
|---|---|
| `ocre-image` | [`ocre-image build -t NAME -o hello.tar hello.wasm`](../containers/BuildingImages.md#with-ocre-image) |
| Ocre | `ocre save -o hello.tar NAME` |
| Docker 25 and later | `docker save -o hello.tar NAME` |
| Podman | `podman save --uncompressed --format oci-archive -o hello.tar NAME`. Without `--uncompressed`, Podman compresses the image, and it gets another digest |
| skopeo | `skopeo copy --preserve-digests docker://NAME oci-archive:hello.tar:NAME`, for an image [in a registry](#get-an-image-from-a-registry) |

`ocre load` reads the standard input if there is no file. It also downloads a file, with http or https:

```sh
ocre load < hello.tar
ocre load http://192.168.1.10:8000/hello.tar
```

- **The name is in the file.** If it has none, or if you want another one, use `-t NAME`.
- If there is already an image with this name, the new one takes the name. Check [what happens with the old one](#a-new-version-of-an-image).
- If the file has several images, all of them are loaded. Then `-t` is not possible.
- If the image has several platforms, only the one that this Ocre runs is stored. `--platform` chooses another one.
- A file of `ocre save` and `ocre-image` begins with the list of its content. So Ocre only stores what it needs, and knows immediately if [the space](#the-space) is not enough. The files of Docker have this list at the end. From the standard input or a URL, Ocre has to store everything first, and then removes what it does not need.

### A new version of an image

- **A container keeps its image.** If you load a new version, the containers that exist still have the old one, also after a restart. To update, remove the container and create it again.
- The new version takes the name. The old one stays without a name, also if no container uses it, and needs space. To remove all of these, use [`ocre image prune`](#remove-an-image). To remove only one, use [its digest](#use-a-digest).
- If it fails, the image that was here before stays, and nothing is left of the new one. If the file has several images, the ones before it are already stored.

### The space

If you update an image, there must be space for both versions, because the old one stays until the new one is complete. If the file begins with the list of its content, Ocre checks the space before it stores the large parts: `There is not enough space. The image needs 512 KB, and 300 KB are free`. If the space ends later, Ocre removes what it has written, and the message has the reason of the system: `The image cannot be stored: No space left on device`.

On NuttX and Zephyr, the program must also fit in the memory. For each container, it needs a free block that is as large as the program.

### To a device

| Way | NuttX | Zephyr |
|---|---|---|
| `ocre -H tcp://... -K ocre.key load hello.tar`, on your computer, with the [remote control](RemoteControl.md) | Yes | Yes |
| `ocre load http://.../hello.tar`, from a web server on your computer | Yes | Yes |
| Copy the file with [`scp`](RemoteShell.md#nuttx), and then `ocre load /data/hello.tar`. This needs the space twice, until you remove the file | Yes | No |
| `ocre load /SD:/hello.tar`, from an SD card or another disk that is mounted | Yes | Yes |
| [In the firmware](../building/samples/firmware.md) | Yes | Yes |

## Save an image

This writes one or more images to a file, for `ocre load`, Docker, Podman or a registry:

```sh
ocre save -o hello.tar ghcr.io/user/hello:1.0
```

Without `-o`, it writes to the standard output, but not to a terminal.

With the [remote control](RemoteControl.md#images), the file is on your computer, and the image comes from the device.

- The digest stays the same.
- If the image had several platforms, only the one that is here is in the file. The list in the file still has the others, so some tools refuse it. For these, use `podman pull oci-archive:hello.tar:1.0`, with the tag at the end.
- If the image was compressed, Linux keeps the compressed file for this. A board has no space for it, and refuses: `The layers were compressed. Build the image with 'compression=uncompressed' to save it`.

**Docker only finds an image whose name has a registry.** It loads one with the name `hello:1.0`, but `docker run hello:1.0` then does not find it. So use a full name if the file is for Docker. Podman finds both.

To send it to a registry, use [`ocre-image push`](../containers/BuildingImages.md#push-it-to-a-registry), or `skopeo copy oci-archive:hello.tar:1.0 docker://ghcr.io/user/hello:1.0`.

## See what is here

```sh
ocre images
```

```text
NAME                    DIGEST        PLATFORM     SIZE   CREATED
ghcr.io/user/hello:1.0  4f1d6c1fb1a6  wasip1/wasm  27 KB  1970-01-01
hello-world:latest      5be0a1c94d27  wasip1/wasm  19 KB  1970-01-01
<none>                  9b0c5e2a7d31  wasip1/wasm  27 KB  2026-12-20
```

`<none>` is an old version that a container still uses. `CREATED` is what the image says. `ocre-image` writes `1970-01-01`, so that the same files always make the same image.

`ocre image inspect` shows everything that an image says, also before you run it:

```sh
ocre image inspect ghcr.io/user/hello:1.0
```

```text
name: ghcr.io/user/hello:1.0
digest: sha256:4f1d6c1fb1a6b7e3a5d0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f6
platform: wasip1/wasm
runtime: wamr/wasip1
size: 27648
created: 1970-01-01T00:00:00Z
program: /hello.wasm
program_size: 25830
entrypoint: /hello.wasm
cmd: --port
cmd: 80
env: MODE=auto
need: led=/dev/led=pin,out,optional
need: server=/dev/server=connection,about=Where to send the values
label: org.opencontainers.image.version=1.0
warning: The protocol 'pin' is experimental
```

The page of the command has [all the fields](cli/ocre.md#ocre-image-inspect).

## Remove an image

```sh
ocre image rm ghcr.io/user/hello:1.0
```

This removes the name. The files are removed with the last name of the image. It is refused if a container uses the image and this is its last name. Remove the container first.

To remove everything that no container uses, and that has no name anymore:

```sh
ocre image prune
```

With `-a`, it also removes the images that have a name, if no container uses them. With `-n`, it only shows what it would remove:

```text
$ ocre image prune -a -n
ghcr.io/user/hello:1.0
sha256:9b0c5e2a7d31
2 images, 54 KB
```

## What an image needs

A program can need something from outside, such as a connection to a server. A good image [says so](../containers/ImageFormat.md#needs). Then Ocre checks it when the container is created. If something is missing, the message has everything at once, and a command that you can copy:

```text
Failed to create container: The image needs more than what was given.
  server   /dev/server   connection   Where to send the values
Optional:
  led      /dev/led      pin,out
For example:
  ocre run -D /dev/server=tcp_client,dst=HOST,port=PORT ghcr.io/user/hello:1.0
```

The columns are the name of the need, the path, what works there, and the description of the author. Replace the words in capital letters. The example only has what is missing, so add it to your own options.

`connection` is a [protocol](vfs/protocols/README.md), and not a driver. Its [page](vfs/protocols/connection.md#which-drivers-fit) has the drivers that you can use. The path is not always a file:

| Second column | Third column | What to give |
|---|---|---|
| A path | A [protocol](vfs/protocols/README.md#the-protocols) | [`-D`](vfs/Mounting.md) or `-v` |
| A name | `env` | `-e NAME=VALUE` |
| A name | `capability` | `-k NAME` |
| A size | `memory` | On a board, stop another container, or use a smaller image |
| A version | `ocre` | A newer Ocre |

**The image gives itself nothing.** What it asks for, you have to allow. There are four exceptions, which [reach nothing outside](../containers/ImageFormat.md#automatic-mounts): `null`, `random`, `timer` and `timerfd`. If the image needs one of them, and you give nothing for its path, Ocre adds it.

For something optional, there is only a warning, and the container is created:

```text
Warning: The image can also use 'led': /dev/led, pin,out
```

### Several files with the same protocol

An image can need the same protocol more than once, for example a server for its values and one for its log. The message has a line for each file, and the name and the path say which one it is:

```text
Failed to create container: The image needs more than what was given.
  log        /dev/log        connection   Server for the log
  upstream   /dev/upstream   connection   Server for the values
For example:
  ocre run -D /dev/log=tcp_client,dst=HOST,port=PORT -D /dev/upstream=tcp_client,dst=HOST,port=PORT ghcr.io/user/hello:1.0
```

Give one option for each path. The drivers can be different: here the values go to a server in the network, and the log to another container of this device:

```sh
ocre run -D /dev/upstream=tcp_client,dst=192.168.1.7,port=5000 \
    -D /dev/log=stream,name=log ghcr.io/user/hello:1.0
```

### If the driver does not fit

If you give something, it must be what the program expects. Otherwise the container is not created:

| Message | What to do |
|---|---|
| `The image needs 'connection' in '/dev/server', and the driver 'net' gives 'network' ('server')` | Use a driver of this [protocol](vfs/protocols/README.md#the-protocols). The last word is the name of the need |
| `The image needs 'pin,out' in '/dev/led', and these options of the driver 'gpio' give 'pin,in' ('led')` | The driver is right, but not its options. The page of the protocol says which ones fit |
| `The image needs a newer Ocre: it does not know the protocol 'http' ('api')` | Update Ocre, or [switch the need off](#switch-off-a-need). The message can also name a word of the protocol, such as `'connection,tls'` |

Two drivers only give a warning, because everything can be behind them. They are useful for tests:

| Message | Meaning |
|---|---|
| `Warning: Ocre cannot check that '/dev/tick' works like a timer, because its driver is 'bind'` | A file of the host is in place of something else, with `-v` or the driver [`bind`](vfs/drivers/bind.md) |
| `Warning: '/dev/server' discards everything, because its driver is 'null'` | The driver [`null`](vfs/drivers/null.md) is in place of something else |

### Switch off a need

Whoever creates the container decides. `--no-need NAME` switches one need off: Ocre does not check it, and does not mount anything for it by itself. The name is in the first column of the message, and in the output of `ocre image inspect`:

```sh
ocre run --no-need led ghcr.io/user/hello:1.0
```

- The option can be used more than once. `--no-need all` switches off all of them.
- If the image has no need with this name, the container is not created: `The image has no need 'let'`. So a mistake does not stay hidden.
- The program then gets an error when it opens the file, and it possibly does not work.

### Volumes of an image

If the image has a volume, such as `/data`, its program wants to write there. Without a volume or a directory for it, there is a warning:

```text
Warning: The container cannot write in '/data'. Use '-v NAME:/data', or '-k filesystem'
```

If the image already has files there, for example an empty database, a new volume gets a copy of them. With `-v`, the files stay when the container is removed. With `-k filesystem`, they are deleted with it. Ocre never creates a volume without a name, as Docker does. [Volumes](../containers/ImageFormat.md#volumes) has the details.

## If an image is refused

An image that Ocre cannot run is refused when it is loaded. These are the messages. If a download fails because of the network or the server, check [this list](cli/ocre.md#if-a-download-fails) instead.

| Message | What to do |
|---|---|
| `The image has linux/amd64 and linux/arm64. Ocre runs: wasip1/wasm, wasip1/wasm/lime1` | The image is not for WebAssembly, or not for this Ocre. Look for another one, or [build it](../containers/BuildingImages.md) |
| `'/hello' is a program for Linux, not WebAssembly` | The image says that it is WebAssembly, but it is not. Tell the author |
| `'/hello.wasm' is a component (wasip2). Ocre runs modules: build it for wasip1` | For example, use the target `wasm32-wasip1` and not `wasm32-wasip2` |
| `The image does not say which program to run. Add to the Containerfile: ENTRYPOINT ["/hello.wasm"]` | Do this, and build the image again |
| `The image runs a shell, '/bin/sh -c'. Write the entrypoint as a list: ENTRYPOINT ["/hello.wasm"]` | The same. Without the brackets, Docker adds a shell, and there is none |
| `The image has no file '/hello.wasm'. It has: '/app/hello.wasm'` | Correct the path in `ENTRYPOINT` or in `COPY` |
| `The image has too many files. This Ocre can use 256` | Put fewer files in it, or build the firmware with a larger [limit](../building/application/NuttxConfiguration.md#images) |
| `Layer 1 is compressed with zstd. Build the image with 'compression=gzip' or 'compression=uncompressed'` | Do this. It is an option of the [output](../containers/BuildingImages.md#with-a-containerfile). A firmware can also be [built without gzip](../building/application/NuttxConfiguration.md#images). The message is then nearly the same |
| `Layer 1 has the type '...', which Ocre does not read` | The image is in another format. For example, a component (WASI preview 2) can have its own type. Look for another image, or [build it](../containers/BuildingImages.md) |
| `This is not an image of a container, but '...'` | A registry can also store other things, such as signatures. Check the name |
| `There is no runtime engine 'wasmtime/wasip1'` | The image was made for exactly this engine. The message comes when the container is created. `-r` with another one tries it anyway |
| `The program is compiled for 'wamr-7', and this Ocre runs 'wamr-6'. Compile it again with the compiler of this version` | This is an [AOT](../containers/WritingContainers.md#aot-images) image for another version of Ocre |
| `The need 'led' is not valid: 'Pin' is not the name of a protocol` | The [label](../containers/ImageFormat.md#the-labels-of-a-need) has a mistake. Tell the author |
| `The image is not valid: a volume is not the absolute path of a directory` | A path in `VOLUME` must begin with `/`, and cannot be `/` or have `..`. Tell the author |
| `The file is not valid: it has the old format of Docker. Save it with Docker 25 or later, or with 'podman save --format oci-archive'` | Do this |
| `The image in the file has no name. Give it one with '-t NAME'` | Do this |
| `The file is not valid: it is a WebAssembly file, and not an image. To make one: ocre-image build -t hello -o hello.tar FILE.wasm` | [Convert it](../containers/BuildingImages.md#convert-a-compiled-wasm-file), and load the file `hello.tar` |
| `The image is not valid: ...` | It is damaged, or larger than the [limits](../containers/ImageFormat.md#limits) |
| `Image 'sha256:...' is damaged. Load it again, or remove it` | An image that is here cannot be read. The others are not affected. Load the same file again, or [remove the image](#remove-an-image) with this digest |
| `Somebody has removed the image in the meantime. Load it again` | The image was already here, so its parts were not stored again. But it was removed before the end of the file |

If the program needs instructions that the runtime engine does not have, or functions that it does not know, the image can be loaded, but no container is created. The message then comes from the runtime engine.

## Security

- An image is only as safe as its author. A container cannot leave its limits, but it can misuse what you give to it.
- https protects the download. Ocre compares each file with its digest before it is stored, so an error in the network does not go unnoticed. It does not read the image again for each start. If the storage gets damaged later, remove the image and load it again.
- The files of an image cannot damage your system: Ocre reads them from the layer. It only copies files into a [volume](#volumes-of-an-image) or the directory of a container, and nothing of them can be outside of it.
- To be sure that you always get the same image, use its [digest](#names).
