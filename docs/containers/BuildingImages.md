<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Building images

This page is for anyone who has a compiled program, and wants to make an image of it for Ocre. How to write the program is in [Writing containers](WritingContainers.md). All the details of the format are in [Image format](ImageFormat.md).

There are two ways. The result is the same kind of image:

| | [`ocre-image`](#with-ocre-image) | [A Containerfile](#with-a-containerfile) |
|---|---|---|
| What it needs | Python 3.8 or newer | Docker with buildx, or Podman |
| Writes the settings that fit a board by default | Yes, for example without compression | With an option |
| Checks the program, and what the image needs | Yes | No. A mistake is found when the image is pulled or loaded |
| The same files always make the same image | Yes, except with gzip and another version of zlib | No, because the time is in it |
| Compiles the program too | No | Possible |

Use `ocre-image` if you have no reason for the other one.

## Convert a compiled .wasm file

A `.wasm` file is what the compiler makes. It is not an image, and Ocre does not run it. One command makes an image of it, and another one gives it to Ocre:

```sh
ocre-image build -t hello:1.0 -o hello.tar hello.wasm
ocre load hello.tar
```

Then run it:

```sh
ocre run --rm hello:1.0
```

This needs no registry, no Docker and no account. `hello:1.0` is the [name](../using/Images.md#names) of the image. It is a local name, because it does not begin with the name of a registry.

If the compiler made a component (WASI preview 2), this fails. Build the program for `wasm32-wasip1` instead.

## With ocre-image

[`ocre-image`](../using/cli/ocre-image.md) is one file with a Python program, in the [Ocre SDK](https://github.com/project-ocre/ocre-sdk). It uses nothing but Python. In a clone of `ocre-runtime`, it is already there, in the submodule `ocre-sdk`. From the root of the repository:

```sh
export PATH="$PATH:$PWD/ocre-sdk/tools"
```

Without the repository, download only this file:

```sh
curl -LO https://raw.githubusercontent.com/project-ocre/ocre-sdk/main/tools/ocre-image
chmod +x ocre-image
```

### Build

```
ocre-image build -t NAME -o FILE [OPTION]... FILE.wasm [ARGUMENT]...
```

The options come first. The program gets the path `/FILE.wasm` in the image. Everything after it are the default arguments, which the user can replace. For example, this is a program that sends values to a server, and has a LED:

```sh
ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar \
    --need "server:/dev/server=connection,about=Where to send the values" \
    --need led:/dev/led=pin,out,optional \
    --env MODE=auto --version 1.0 --license Apache-2.0 --source https://example.com/hello \
    hello.wasm --port 80
```

It prints the digest of the image. If something in the image is only [experimental](../using/vfs/protocols/README.md#names-are-a-promise), it also says so:

```text
Note: These protocols are experimental, and can change in a later Ocre: pin
sha256:4f1d6c1fb1a6b7e3a5d0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f6
```

The page of the command has [all the options](../using/cli/ocre-image.md#ocre-image-build), and [what to do](../using/cli/ocre-image.md#if-ocre-image-build-fails) if something is not right. In short:

- The program must be a module for WASI preview 1. With `clang`, this is the target `wasm32-wasip1`.
- By default, the layer is not compressed, which is [right for a board](ImageFormat.md#layers).
- The same options and files always give the same digest. So the time in the image is always `1970-01-01`.

### Options in a file

With `--from`, the options are in a file in the format TOML. This needs Python 3.11 or newer:

```toml
tag = "ghcr.io/user/hello:1.0"
program = "hello.wasm"
arguments = ["--port", "80"]
env = ["MODE=auto"]
version = "1.0"
license = "Apache-2.0"
source = "https://example.com/hello"
need = [
    "server:/dev/server=connection,about=Where to send the values",
    "led:/dev/led=pin,out,optional",
]
```

```sh
ocre-image build --from hello.toml -o hello.tar
```

[Options in a file](../using/cli/ocre-image.md#options-in-a-file) has the names and the rules.

### With CMake

The Ocre SDK has a function for CMake, which adds the image to the build:

```cmake
include(ocre-sdk/ocre_image.cmake)

add_executable(hello.wasm hello.c)
ocre_image(TARGET hello.wasm
    NAME ghcr.io/user/hello:1.0
    NEEDS "server:/dev/server=connection"
    ENV MODE=auto
    OPTIONS --version 1.0
    CMD --port 80)
```

It makes `hello.tar` in the build directory, together with everything else that `make` builds.

- `TARGET` and `NAME` are needed. The compiler must be the one of the WASI SDK, with its toolchain file.
- `OPTIONS` can have every other option of [`ocre-image build`](../using/cli/ocre-image.md#ocre-image-build).
- `CMD` is the last one: everything after it is for the program.
- `OUTPUT` is another name for the file. The default is the name of the target, with `.tar` and not `.wasm`.

## With a Containerfile

If you use Docker or Podman already, write this `Containerfile` or `Dockerfile`:

```dockerfile
FROM scratch
COPY hello.wasm /
ENTRYPOINT ["/hello.wasm"]
CMD ["--port", "80"]
ENV MODE=auto
LABEL org.project-ocre.need.server="/dev/server=connection,about=Where to send the values"
LABEL org.project-ocre.need.led="/dev/led=pin,out,optional"
LABEL org.opencontainers.image.version="1.0"
```

- `FROM scratch` means that nothing else is in the image. An image of Linux as the base does not work.
- `ENTRYPOINT` must be a list, with the brackets. Otherwise, Docker adds a shell.
- [Settings](ImageFormat.md#settings) has the other instructions, and what Ocre does with them.

Build it with Docker:

```sh
docker buildx build --platform wasip1/wasm --provenance=false \
    --output type=oci,dest=hello.tar,compression=uncompressed,name=ghcr.io/user/hello:1.0 .
ocre load hello.tar
```

| Part | Why |
|---|---|
| `--platform wasip1/wasm` | The [platform](ImageFormat.md#platform). Without it, the image would be for Linux, and Ocre refuses it |
| `--provenance=false` | Without it, some builders add a record about the build, as one more entry of the image. Ocre ignores it, but it needs space |
| `compression=uncompressed` | A board needs less memory for the download, and can save the image |
| `name=...` | The name of the image in the file |

Or with Podman:

```sh
podman build --platform wasip1/wasm -t ghcr.io/user/hello:1.0 .
podman save --uncompressed --format oci-archive -o hello.tar ghcr.io/user/hello:1.0
ocre load hello.tar
```

`--uncompressed` keeps the layer and its digest as they are. Without it, Podman always compresses the layer.

### Other files

An image can have more than the program, for example the pages of a web server:

```dockerfile
FROM scratch
COPY server.wasm /
COPY web /web
ENTRYPOINT ["/server.wasm"]
```

With `ocre-image`, this is `--file /web=web`. The program opens the files at their path, such as `/web/index.html`. **It cannot change them.** For a directory where it writes, add `VOLUME`, or `--volume`: [Volumes](ImageFormat.md#volumes) explains what the user then has to do, and what happens with the files that are already in it.

On a board, everything in the image needs space in the flash, also what the program never reads.

### Compile in the build

A first stage can compile the program, so nobody needs the WASI SDK. It has to run on the platform of your computer, and not on `wasip1/wasm`:

```dockerfile
FROM --platform=$BUILDPLATFORM ghcr.io/webassembly/wasi-sdk:wasi-sdk-29 AS build
COPY hello.c /
RUN /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -Wl,--strip-all -o /hello.wasm /hello.c

FROM scratch
COPY --from=build /hello.wasm /
ENTRYPOINT ["/hello.wasm"]
```

## Say what the program needs

The program opens `/dev/server`, but only you know this. If the image says it, the user gets a [clear message](../using/Images.md#what-an-image-needs) when something is missing, and the program never starts without it:

| The program | `--need` | In a Containerfile, after `LABEL` |
|---|---|---|
| Talks to one server | `server:/dev/server=connection` | `org.project-ocre.need.server="/dev/server=connection"` |
| Is a server on one port | `web:/dev/web=server` | `org.project-ocre.need.web="/dev/web=server"` |
| Chooses servers itself | `network:/net=network,connect` | `org.project-ocre.need.network="/net=network,connect"` |
| Has a LED, but also works without | `led:/dev/led=pin,out,optional` | `org.project-ocre.need.led="/dev/led=pin,out,optional"` |
| Uses a timer that it starts itself | `tick:/dev/tick=timer` | `org.project-ocre.need.tick="/dev/tick=timer"` |
| Must save files | `data:/data=directory`, and `--volume /data` | `org.project-ocre.need.data="/data=directory"`, and `VOLUME /data` |
| Needs a password | `token:env=TOKEN` | `org.project-ocre.need.token="env=TOKEN"` |

- Choose the [protocol](../using/vfs/protocols/README.md) that has everything that the program does, and not more. Then the user has the most ways to run it.
- Use one need for each file, also if the protocol is the same. For example, a program with two servers has `--need upstream:/dev/upstream=connection` and `--need log:/dev/log=connection`.
- Add `about=TEXT` if the user has to know something, for example which server it is.
- Use the same paths in all your programs: `/net` for the network, and names in `/dev` for the rest.
- **Never put a password or a key in an image.** Everybody who has the image can read it. Use `env=NAME` for it.

[Needs](ImageFormat.md#needs) has the complete rules.

## Several platforms

One name can have a program for each processor, together with the normal one. This is for programs that are [compiled ahead of time](WritingContainers.md#aot-images), which are faster. Each Ocre takes the one that fits:

```sh
ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar \
    --platform wasip1/wasm \
    --platform wasip1/arm/v8m=hello.aot \
    hello.wasm --port 80
```

- `hello.wasm` is for the platform without a file. In the image, the program has the name `/hello.wasm` for all of them.
- Always add `wasip1/wasm`. It runs everywhere, also after an update of Ocre that needs another version of the compiled files. If you forget it, there is a note.
- `ocre-image` reads the version of a compiled file, and writes it to the image.
- [This list](ImageFormat.md#aot) has the platforms of the processors.

This is also possible with buildx, but then you have to write the [format](ImageFormat.md#aot) of each compiled file into a label yourself. So `ocre-image` is easier.

### lime1

With `clang -mcpu=lime1`, the program uses more instructions of WebAssembly, and is a bit smaller. Then its platform is `wasip1/wasm/lime1`: add `--platform wasip1/wasm/lime1`. Not every other runtime engine can run it.

## Push it to a registry

`ocre` itself cannot push an image: it only downloads them. `ocre-image` pushes the file that it has built. The name of the image must begin with the registry, and you have to [log in](#log-in-to-push) before:

```sh
ocre-image push hello.tar
```

This sends all the images of the file, each one to its name, and prints the name with the digest. To use other names, write them at the end:

```sh
ocre-image push hello.tar ghcr.io/user/hello:1.0 ghcr.io/user/hello:latest
```

The file can also come from Docker, Podman, skopeo or `ocre save`. For a registry without https, add `--plain-http`. The page of the command has [the errors](../using/cli/ocre-image.md#if-ocre-image-push-fails).

A new package on GitHub can be private. Then make it public in its settings, so that Ocre can pull it without a password.

With Docker, `docker buildx build --push` also works. Replace the option `--output` with `--output type=registry,compression=uncompressed,name=ghcr.io/user/hello:1.0`.

### Log in to push

There are three ways to give `ocre-image push` your user and password:

| Way | When |
|---|---|
| [The login of Docker or Podman](#with-docker-or-podman) | On your computer, if you have one of them |
| [The password on the standard input](#with-the-standard-input) | Without these programs, or in a script |
| [The token of the workflow](#in-github-actions) | In GitHub Actions |

For `ghcr.io`, the user is your name on GitHub, and the password is a token with the permission `write:packages`, and not the password of your account.

`ocre login` is not for this. It saves a password for `ocre pull`, which should only be able to read.

#### With Docker or Podman

Log in once. `ocre-image` then finds the password, also if it is in the keychain of your computer:

```sh
docker login ghcr.io
ocre-image push hello.tar
```

`podman login ghcr.io` works in the same way.

#### With the standard input

Give the user in the command, and the password on the standard input. Nothing is saved:

```sh
ocre-image push -u USER --password-stdin hello.tar < password.txt
```

There is no option for the password itself, because everybody on the computer could read it in the list of processes.

#### In GitHub Actions

Each workflow gets a token, so you do not have to create one. It needs the permission to write packages:

```yaml
permissions:
  packages: write
steps:
  - run: echo "$TOKEN" | ocre-image push -u ${{ github.actor }} --password-stdin hello.tar
    env:
      TOKEN: ${{ secrets.GITHUB_TOKEN }}
```

## Sign an image

With a signature, a user can be sure that the image comes from you. [Only run signed images](../using/Images.md#only-run-signed-images) explains how Ocre checks it.

First create a key pair, once. This asks for a new password:

```sh
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -aes256 -out release.key
openssl pkey -in release.key -pubout -out release.pem
```

`release.key` is the private key. Keep it secret, and keep a copy: without it, you cannot sign new versions for the devices that trust it. `release.pem` is the public key, for everybody who should trust your images.

Then sign the image when you build it, and push both:

```sh
ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar --sign-key release.key hello.wasm
ocre-image push hello.tar
```

- `ocre-image` never reads the private key. It gives the name of the file to `openssl`, which asks for the password.
- With `--sign-with cosign`, it uses the program `cosign` instead. Then `--sign-key` can also be the address of a key in a cloud or on a USB device, as `cosign` accepts it.
- The signature is for the digest. After each change of the image, sign it again.

An image that is already in a registry, for example one that you built with Docker, can be signed with [cosign](https://github.com/sigstore/cosign) 3. Use the digest, and not the tag:

```sh
openssl pkey -in release.key -out plain.key
cosign import-key-pair --key plain.key --output-key-prefix release-cosign
rm plain.key
cosign sign --key release-cosign.key --use-signing-config=false --tlog-upload=false ghcr.io/user/hello@sha256:DIGEST
```

The first three commands are only needed once: `cosign` has its own format for a key with a password, so it needs the key without one for a moment. The two options of the last one mean that there is no entry in a public log, which a key of your own does not need.

### The key of the Ocre project

The images in `ghcr.io/project-ocre/samples` are signed. The public key is in the file [`ocre.pem`](https://github.com/project-ocre/ocre-sdk/blob/main/ocre.pem) of the Ocre SDK. It is only for these images.

## A registry for tests

To try an image on a board, you do not need a real registry. `ocre-image` can be one, for the images in one or more files:

```sh
ocre-image serve hello.tar
```

It prints the commands for the board, with the address of your computer, and runs until you press Ctrl-C:

```text
ocre pull --plain-http 192.168.1.10:5000/user/hello:1.0
```

The name is the one of the image, with your computer as the registry. The [options](../using/cli/ocre-image.md#ocre-image-serve) choose another port or address. Everybody in the network can read the images, but nobody can change them.

Docker can pull from it too. If it says `server gave HTTP response to HTTPS client`, add the address to `insecure-registries` in its `daemon.json`.

To load the file without a registry, a [web server](../using/Images.md#to-a-device) is enough.

## Run it in other programs

Podman can run the same image, if `crun` has WebAssembly. For Docker, the name must have a registry: it loads an image with the name `hello:1.0`, but then does not find it. [Run the same image in both](../using/DifferencesFromPodman.md#run-the-same-image-in-both) has the commands. Docker and Podman ignore the needs of the image.
