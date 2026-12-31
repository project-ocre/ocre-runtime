<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Image format

This page is for anyone who writes a tool that makes or reads images for Ocre, or wants to know every detail of the format. To make an image, check [Building images](BuildingImages.md). To use one, check [Images](../using/Images.md).

An image for Ocre is a normal OCI image, as Docker and Podman build, push and pull. Ocre follows these specifications:

- [OCI image format](https://github.com/opencontainers/image-spec) 1.1, with its image layout for files
- [OCI distribution](https://github.com/opencontainers/distribution-spec) 1.1, for registries
- [Wasm OCI Artifact](https://tag-runtime.cncf.io/wgs/wasm/deliverables/wasm-oci-artifact/) v0 of the CNCF, as a second format

What Ocre adds is only in [labels](#labels-of-ocre), so other tools can read these images too.

## Words

| Word | Meaning |
|---|---|
| Digest | `sha256:` and the hash of a file, with 64 hexadecimal digits. If the content changes, the digest changes |
| Layer | A tar file with files of the image |
| Config | A JSON file with the arguments, the environment, the labels and the platform |
| Manifest | A JSON file with the digests and sizes of the config and of the layers |
| Index | A JSON file with one manifest for each platform |
| Layout | A directory or a tar file with all of these: `oci-layout`, `index.json`, and the files in `blobs/sha256` |

The digest of an image is the one of its index. If it has no index, it is the one of its manifest.

## What Ocre reads

| Format | How to recognize it | Use |
|---|---|---|
| OCI image | The type of the config is `application/vnd.oci.image.config.v1+json` | Recommended |
| The same with the types of Docker | The types begin with `application/vnd.docker.` | The content is the same. Docker writes it with `oci-mediatypes=false`, and older tools do |
| Wasm OCI Artifact | The type of the config is `application/vnd.wasm.config.v0+json`, and there is one layer with the type `application/wasm` | It has only the program, without settings and needs |
| The same without a config | `artifactType` is `application/vnd.wasm.config.v0+json`, and the config is empty | As the artifact. `oras push --artifact-type` writes it |

The program must be a WebAssembly module for WASI preview 1, or such a module that is [compiled ahead of time](#aot). A component (WASI preview 2) is refused in all the formats. Its file begins with the bytes `00 61 73 6d 0d 00 01 00`, and the one of a module with `00 61 73 6d 01 00 00 00`. Ocre always looks into the file, because some tools write the wrong platform for an artifact.

A plain `.wasm` file is not an image. [Convert it](BuildingImages.md#convert-a-compiled-wasm-file) first.

## Platform

The platform says what the program needs to run. As in every OCI image, it is `os/architecture/variant`, and the variant can be missing:

| Part | What it is for Ocre | Examples |
|---|---|---|
| `os` | The interface: the functions that the program can call | `wasip1` |
| `architecture` | `wasm`, or the processor of an [AOT](#aot) program | `wasm`, `arm`, `xtensa` |
| `variant` | For `wasm`, the instructions that the program needs. For a processor, its variant | `lime1`, `v8m`, `esp32s3` |

| Platform | The program |
|---|---|
| `wasip1/wasm` | A WebAssembly module for WASI preview 1. Use this one if you are not sure |
| `wasip1/wasm/lime1` | The same, with the instructions of [Lime1](https://github.com/WebAssembly/tool-conventions/blob/main/Lime.md). `clang -mcpu=lime1` makes it |

`lime1` is a set of instructions, and not an interface. So an image needs both words.

When Ocre reads an image, `wasi` means `wasip1`, and `wasm32` means `wasm`. Older images have these names. Do not write them.

The platform is in the config of the image. If there is an index, it is there too, and both must be the same. An index with only one image can be without it, as Docker, Podman and skopeo write it for a file. If the config has no platform, the image is refused. A Wasm OCI Artifact is different: some tools write a wrong platform, so Ocre does not compare it, and only looks at the program.

### AOT

An [AOT program](WritingContainers.md#aot-images) is compiled for one processor. Its `architecture` is this processor, and never `wasm`. So a tool that does not know this format cannot choose it by accident.

| Platform | Processor | For example |
|---|---|---|
| `wasip1/amd64` | x86-64 | A PC with Linux |
| `wasip1/arm64` | 64-bit Arm | A Raspberry Pi with Linux |
| `wasip1/arm/v7` | 32-bit Arm Cortex-A | QEMU with NuttX |
| `wasip1/arm/v8m` | Arm Cortex-M33 | Pico Plus 2 W, B-U585I-IOT02A |
| `wasip1/xtensa/esp32s3` | The one of the ESP32-S3 | ESP32-S3-DevKitC-1, but not with Zephyr |

The config must also have the label `org.project-ocre.aot`, with the format of the compiled file: the name of the engine, `-`, and the version of its format, such as `wamr-6`. An update of the runtime engine can change this version. Ocre reads the label before it downloads the program.

The platform does not say everything about a processor, for example if the program uses its floating point unit. If the program does not fit, the runtime engine refuses it when the container is created.

An image with AOT programs should always have a `wasip1/wasm` too. Then it also runs where none of the compiled ones fits.

### The runtime engine

An image can ask for exactly one runtime engine, with the label `org.project-ocre.runtime`. The value is the name of the engine, such as `wamr/wasip1`. Only do this if the program does not work with another one.

Ocre chooses the engine in this order:

1. The one that the user chose with `ocre run -r`. If the image asks for another one, there is a warning.
2. The one of the label. If this Ocre does not have it, the container is not created.
3. The first one that can run a platform of the image. The order is the one in which the engines were [registered](../building/application/CustomRuntime.md#register-and-select-it).

With 1 and 2, the platform is only used to choose from an index. The engine itself then decides if it can run the program.

### Which platform of an index

For each engine, in the order from above, Ocre takes the first of these that the index has:

1. AOT for this processor, if the format in the label `org.project-ocre.aot` is the one of this engine
2. `wasm` with a variant that the engine has
3. `wasm` without a variant

The entries with the platform `unknown/unknown` are ignored. Some tools add them for signatures and records about the build.

The option `--platform` of `ocre pull` and `ocre load` chooses another entry, for example to [save the image](../using/Images.md#save-an-image) for another device.

## Settings

These are the fields of the config. In a Containerfile, they are the words in the first column:

| Field | What Ocre does |
|---|---|
| `ENTRYPOINT` | The [program](#entrypoint-and-cmd), which is a file in the image, and its first arguments. It must be a list: `ENTRYPOINT ["/hello.wasm"]` |
| `CMD` | More arguments, if the user gives none. Without `ENTRYPOINT`, the first word is [the program](#entrypoint-and-cmd) |
| `ENV` | Environment variables. `-e NAME=VALUE` replaces the one with the same name, or adds one |
| `WORKDIR` | Only used to find a program with a relative path. If it is not `/`, there is a warning, because WASI has no working directory |
| `VOLUME` | A directory where the program wants to write. Check [volumes](#volumes) |
| `STOPSIGNAL` | Only `SIGTERM` is possible. With another one, there is a warning, and the container gets `SIGTERM` |
| `EXPOSE`, `LABEL` | Shown by `ocre image inspect`. The [labels of Ocre](#labels-of-ocre) have a meaning |
| `USER`, `HEALTHCHECK`, `ONBUILD` | Ignored |

- `argv[0]` is the first word of `ENTRYPOINT`, such as `/hello.wasm`. For a Wasm OCI Artifact, it is the last part of the name of the image, without the tag: `hello` for `ghcr.io/user/hello:1.0`.
- Docker and Podman add the variable `PATH` to each image. Ocre gives it to the container too, because the specification does not allow a change. `ocre-image` does not write it.
- The settings are read each time that the container starts. They cannot change, because the container belongs to the digest of the image and not to its name.

### ENTRYPOINT and CMD

They work as in Docker. Use `ENTRYPOINT` for the program, and `CMD` for the arguments that a user can replace:

```dockerfile
ENTRYPOINT ["/hello.wasm"]
CMD ["--port", "80"]
```

| Command | What runs |
|---|---|
| `ocre run IMAGE` | `/hello.wasm --port 80` |
| `ocre run IMAGE --port 90` | `/hello.wasm --port 90` |
| `ocre run --entrypoint /other.wasm IMAGE` | `/other.wasm`. `CMD` is not used, because it is for the other program |
| `ocre run --entrypoint /other.wasm IMAGE -v` | `/other.wasm -v` |

An image can also have only `CMD ["/hello.wasm", "--port", "80"]`. Then the arguments of the user replace all of it, also the program:

| Command | What runs |
|---|---|
| `ocre run IMAGE` | `/hello.wasm --port 80` |
| `ocre run IMAGE /other.wasm -v` | `/other.wasm -v` |
| `ocre run IMAGE --port 90` | Nothing: the image has no file `/--port`. With `ENTRYPOINT`, this works |

- `--entrypoint ""` removes the `ENTRYPOINT` of the image. Then the first argument is the program.
- The program must be a file in the image, for the platform of the image. Ocre checks the one of the image when the image is loaded, and another one when the container is created.
- A relative path begins at `WORKDIR`. Ocre does not look into the directories of `PATH`.
- A Wasm OCI Artifact has only one program, so `--entrypoint` is an error. All the arguments of the user go to this program.

### Volumes

`VOLUME /data` says that the program writes in `/data`. It gives the container nothing by itself, and Ocre does not create a volume without a name:

| The user gives | What `/data` is in the container |
|---|---|
| `-v NAME:/data` | The volume. If it is new or empty, it first gets a copy of the files that the image has in `/data` |
| `-v NAME:/data:ro` | The volume, which the container cannot change. If it is empty when the container is created, the container reads the files of the image there, without a copy. On Linux, this is decided again at each start. [Volumes](../using/cli/ocre.md#volumes) has the details. There is a warning, because the program wants to write |
| `-v /srv/data:/data` | The directory of the host, without a copy |
| `-k filesystem` | Its own copy of these files, which it can change. It is deleted with the container |
| Neither | The [files of the image](#files-of-an-image), which are read-only. If it has none there, `/data` does not exist. In both cases, there is a warning |

The first two rows are the same for a directory that is not in `VOLUME`. The copy is made only once: when the container is created. If the program removes all the files later, they do not come back. Links become copies of the files and directories where they lead, and a link that leads to nothing is left out. A new version of the image does not change the files that are already in a volume.

To require it, add a [need](#needs) for the same path: `LABEL org.project-ocre.need.data="/data=directory"`. Then the container is not created without `-v` or `-k filesystem`.

## Layers

- A layer is a tar file, without compression or with gzip. Its type is `application/vnd.oci.image.layer.v1.tar` or `application/vnd.oci.image.layer.v1.tar+gzip`. `zstd` is refused, because it can need up to 8 MB of memory to unpack.
- **For a board, do not use compression.** To unpack gzip, Ocre needs 41 KB more memory while it loads the image, and `ocre save` then does not work [on a board](../using/Images.md#save-an-image).
- `./` and `/` at the beginning of a path, and a second `/`, are removed. If a path has `..`, the image is refused.
- If two layers have the same file, the one of the last layer is used.
- A file cannot be inside of another file or of a link. For example, if `link` is a symbolic link to a directory, a layer with `link/x` is refused. Write the real path.
- A file with the name `.wh.NAME` hides `NAME` of the layers before it, and `.wh..wh..opq` hides everything in its directory. These are the rules of OCI for files that a later layer removes.

Ocre keeps the tar file as it is, and reads from it. Nothing of a layer becomes a file in the file system of the device, except for the copy in a [volume](#volumes).

## Files of an image

An image has a program, and it can have other files, such as the pages of a web server, or a second program. The container sees them at the same path, without any option:

- **They are read-only.** The program gets the error `EROFS` if it tries to change one. `VOLUME` is for what it [writes](#volumes).
- They need no right, because they are nothing from outside. All the containers of an image read the same data, so it is stored only once.
- Each entry at the top of the image, such as `/web`, is one [virtual file or directory](../using/vfs/README.md). `/` itself stays free, so `-k filesystem` works as always.
- If the user gives something for a longer path, it is inside of it: with `-v uploads:/web/upload`, only this directory of `/web` can be written. If it is the same path, the files of the image are hidden.
- Links work, also symbolic ones, and at most 8 one after the other. A link never leads out of the image.
- Ocre ignores the owner, the permissions and the time of a file, because the container does not see users. A device, a named pipe and a sparse file are refused.
- The program is in the image too, so the container can read it. But if the image has nothing else, the container sees no files, and not the program either. So such a container is as small and as fast as possible.

If the files are in the image, a need for `directory` or `file` with the word `ro` is already there.

On NuttX and Zephyr, this needs the virtual files, which are enabled in our firmware.

## Needs

A program usually needs something from outside, such as a connection, a pin or a password. The image can say so. Then Ocre checks it when the container is created, and the user gets a clear message before the program runs.

**A need never gives a right.** The image asks, and whoever creates the container decides. The only exceptions are the [files that reach nothing outside](#automatic-mounts).

### The labels of a need

Each need is one label. This is how they look in a Containerfile:

```dockerfile
LABEL org.project-ocre.need.server="/dev/server=connection,about=Where to send the values"
LABEL org.project-ocre.need.led="/dev/led=pin,out,optional"
LABEL org.project-ocre.need.tick="/dev/tick=timer"
LABEL org.project-ocre.need.token="env=TOKEN,about=Key of the service"
LABEL org.project-ocre.need.sockets="capability=networking,optional"
LABEL org.project-ocre.need.memory="memory=2M"
LABEL org.project-ocre.need.ocre="ocre=0.9.0"
```

The grammar is the one of the option [`-D`](../using/vfs/Mounting.md#the-option):

```text
label      = "org.project-ocre.need." NAME "=" SUBJECT *( "," WORD )
NAME       = 1 to 32 of a-z 0-9 "-"
SUBJECT    = PATH "=" PROTOCOL / "env=" VARIABLE / "capability=" CAPABILITY / "memory=" SIZE / "ocre=" VERSION
PROTOCOL   = a-z, then a-z 0-9 "-". With a prefix: parts of a-z 0-9 "-" with "." between them.
             At the end can be "/" and a number from 1 to 9999
VARIABLE   = a letter or "_", then letters, digits and "_"
CAPABILITY = a-z or 0-9, then a-z 0-9 "_" "." ":" "-"
SIZE       = a number, more than 0, then nothing, "K", "M" or "G"
VERSION    = three numbers with "." between them, such as 0.9.0
WORD       = word of the protocol / "optional" / "about=" TEXT
```

An image can have [several needs with the same protocol](#several-needs-with-the-same-protocol).

| Subject | What the program needs | When it is there |
|---|---|---|
| `PATH=PROTOCOL` | A file or directory at this path, which works like the [protocol](../using/vfs/protocols/README.md) says | A `-D`, `-v` or `-k` gives this path, and [the protocol fits](#when-a-protocol-fits) |
| `env=NAME` | An environment variable | With `-e NAME=VALUE`, or an `ENV` of the image. It can be empty |
| `capability=NAME` | A [capability](WritingContainers.md#capabilities) | With `-k NAME` |
| `memory=SIZE` | Memory for the container, after the program is loaded. A number of bytes, or with `K`, `M` or `G` at the end. Each one is 1024 times the one before | On NuttX and Zephyr, if the largest free block is large enough when the container is created. Always on Linux |
| `ocre=VERSION` | This version of Ocre, or a newer one | The version of the Ocre that creates the container |

- **A need is required, unless it has the word `optional`.** So a word that somebody forgets gives a clear message, and not a program that behaves in a strange way.
- `about=TEXT` is for the user who has to give it. It is one line.
- `=`, `,` and `\` in a path or in a text need a `\` before them, as in `about=Name\, or address`. This is the same in a Containerfile, with single or double quotes.
- The name makes the label different from the others. If an image is made from another one with `FROM`, a label with the same name replaces the need. An empty value removes it: `LABEL org.project-ocre.need.led=""`.
- An image can have 32 needs. Each value can have 256 bytes.
- A word is written exactly as in the table of its protocol, in lowercase and without `\`. It can only be there once. `ro` and `wo` together, or `in` and `out`, are not valid.
- A path must be absolute and without `..`. `.` and a second `/` are removed.
- The value is UTF-8, without control characters.

If a need is not valid, the image is refused, and the message has the reason: `The need 'led' is not valid: 'Pin' is not the name of a protocol`.

The Ocre SDK has a list of [valid and wrong needs](https://github.com/project-ocre/ocre-sdk/blob/main/tools/needs.txt), and one of [names of images](https://github.com/project-ocre/ocre-sdk/blob/main/tools/references.txt), to test another program.

### Several needs with the same protocol

There is one label for each file, and not one for each protocol. So a program that uses two connections has two needs with the protocol `connection`. Each one has its own name and its own path:

```dockerfile
LABEL org.project-ocre.need.upstream="/dev/upstream=connection,about=Server for the values"
LABEL org.project-ocre.need.log="/dev/log=connection,optional,about=Server for the log"
```

Ocre checks each need alone. The user gives each path its own driver, and they can be different: [one option for each](../using/Images.md#several-files-with-the-same-protocol). One can also be optional, as here.

It is the same for the variables: one label for each `env=NAME`.

### Required and optional

| | Required | Optional |
|---|---|---|
| Not given | The container is not created | A warning |
| Given, with a protocol that does not fit | The container is not created | The same, because the user wanted to give it |
| A subject, a protocol or a word that this Ocre does not know | The container is not created: `needs a newer Ocre` | A warning |

[Images](../using/Images.md#what-an-image-needs) has the messages, and how to switch off a need with `--no-need`.

### When a protocol fits

A [protocol](../using/vfs/protocols/README.md) says what the program can do with the file. It is not the name of a driver, so the user can choose between all the drivers that serve it. A driver fits if:

- it serves this protocol, and
- it has all the words of the need. Without words in the need, only the name of the protocol counts.

The [files of the image](#files-of-an-image) serve `file,ro` and `directory,ro`. So a need without `ro` still asks for a volume.

These words have their own rule:

| Word | Rule |
|---|---|
| `ro` | The program only reads. A file for both directions fits too. The other way around, a file that is read-only does not fit a need without `ro` |
| `wo` | The same for a program that only writes |
| `lost`, `width=N` | They change what the program reads. So the need and the driver must have the same |

Two drivers are special, because Ocre cannot know what is behind them. They give a warning and not an error:

| Driver | Warning |
|---|---|
| [`bind`](../using/vfs/drivers/bind.md), and `-v`, for a protocol that is not `file`, `directory` or `device` | `Ocre cannot check that '/dev/tick' works like a timer, because its driver is 'bind'` |
| [`null`](../using/vfs/drivers/null.md), for every protocol that is one file | `'/dev/server' discards everything, because its driver is 'null'` |

A directory can never be a file. So for [`pin`](../using/vfs/protocols/pin.md), [`network`](../using/vfs/protocols/network.md), [`topics`](../using/vfs/protocols/topics.md) and `directory`, a single file is always an error, also with `bind` and `null`. For `file`, `device` and the other protocols, a directory is an error.

### Automatic mounts

Some files give a container nothing from outside. So nobody has to allow them. If a need has one of these protocols, without a word, and the user gives nothing for its path, Ocre mounts the driver by itself:

| Need | Ocre mounts |
|---|---|
| `PATH=null` | `-D PATH=null` |
| `PATH=random` | `-D PATH=random` |
| `PATH=timer` | `-D PATH=timer`. [The timer does not run](../using/vfs/protocols/timer.md#the-program-starts-the-timer) until the program starts it |
| `PATH=timerfd` | `-D PATH=timerfd` |

- This happens once, when the container is created. Ocre saves it with the [settings of the container](../how-it-works/StateInformation.md#settings-of-a-container), as if the user had written it.
- It is the same for optional needs.
- It costs memory and an open file, as every virtual file. To prevent it, use [`--no-need NAME`](../using/Images.md#switch-off-a-need).
- If it is not possible, for example because the driver is not in the firmware or the system has no good random numbers, this counts as not given.

## Signatures

A signature says that the owner of a key has accepted exactly this image. [Images](../using/SignedImages.md#only-run-signed-images) explains how a user chooses the keys, and [Building images](BuildingImages.md#sign-an-image) how to sign. This is the format, which is the one of [cosign](https://github.com/sigstore/cosign) 3 with a key pair:

- The signature is a small image of its own. Its manifest has the field `subject`, with the digest of the signed image. If there is an index, this is the digest of the index.
- It has one layer with the type `application/vnd.dev.sigstore.bundle.v0.3+json`. This is a text with the digest, and an ECDSA signature of the text. For a key of the type P-384, the hash of the signature is SHA-384, and for P-521 it is SHA-512. Ocre ignores the signatures of other types, such as P-256.
- In a registry, Ocre finds it with the referrers API. If the registry does not have this, it reads the tag `sha256-HEX`, as the specification of OCI says. With a trusted key, it also does this if the registry knows no signature. `HEX` are the digits of the digest.
- In a file, it is one more entry of `index.json`.

Ocre checks that one of the trusted keys has made the signature, and that the digest in the text is the one of the image. It ignores everything else, such as certificates, annotations and the time.

**A signature does not contain the name or the version of the image.** Somebody who controls the registry can give an older signed image for a tag, or another one that was signed with the same key.

## Labels of Ocre

| Label | Meaning |
|---|---|
| `org.project-ocre.need.NAME` | A [need](#needs) |
| `org.project-ocre.runtime` | The exact [runtime engine](#the-runtime-engine) |
| `org.project-ocre.aot` | The format of a [compiled program](#aot) |

Other labels that begin with `org.project-ocre.` are for later versions. Ocre ignores them, and `ocre image inspect` shows them.

Use the [labels of OCI](https://github.com/opencontainers/image-spec/blob/main/annotations.md) for everything else, such as `org.opencontainers.image.version`, `.licenses` and `.source`.

## Limits

The data can come from the network, so Ocre checks everything. An image is refused if it is larger than this:

| | Limit |
|---|---|
| Index, manifest and config | 64 KB each. Usually they have less than 2 KB |
| Levels of a JSON file | 32 |
| A key that Ocre reads, twice in the same object | Not allowed, because two programs could understand it differently |
| Layers | 32 |
| Manifests in an index | 64 |
| Signatures | Ocre keeps 8. If there are more, the ones of the trusted keys come first. From a registry, it reads at most 8 pages of the referrers API, and at most 64 signatures |
| Files in an image | 4096 on Linux. 256 on NuttX and Zephyr, with an option of the build. Each directory, link and file of each layer counts, also if a later layer replaces or removes it |
| The path of a file, and the target of a link | 1024 bytes |
| Arguments, variables, labels, volumes and ports | 256 of each |
| A layer, compressed and unpacked | 1 GB, and the free space |
| Digests | Only `sha256` |
| Sizes | Each file must have exactly the size that the manifest says |

If one of them is not met, the message usually begins with `The image is not valid:`, and says what is wrong. [If an image is refused](../using/Images.md#if-an-image-is-refused) has the other ones.
