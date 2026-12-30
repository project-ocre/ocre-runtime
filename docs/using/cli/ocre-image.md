<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# ocre-image

`ocre-image` builds OCI images from WebAssembly programs, and pushes them to a registry. This page is for anyone who already knows what to do, and looks for an option or an error. [Building images](../../containers/BuildingImages.md) is the guide, with examples for each step.

**It is not a part of `ocre`.** It runs on the computer where you build images, with Linux, macOS or another system that has Python 3.8 or newer. It is one file in the [Ocre SDK](https://github.com/project-ocre/ocre-sdk), `tools/ocre-image`, and needs no Docker and no other packages. [Here](../../containers/BuildingImages.md#with-ocre-image) is how to get it. The packages and the firmware of Ocre do not have it.

## Synopsis

```
ocre-image COMMAND [OPTION...] [ARGUMENT...]
```

## Commands

| Command | What it does |
|---------|--------------|
| [`ocre-image build`](#ocre-image-build) | Makes a file with an image from a WebAssembly file, and can sign it |
| [`ocre-image store`](#ocre-image-store) | Writes the images of files into a working directory of Ocre |
| [`ocre-image push`](#ocre-image-push) | Sends the images of a file to a registry |
| [`ocre-image serve`](#ocre-image-serve) | Is a small registry for the other computers in the same network |

`ocre-image --help` shows the commands, and `ocre-image build --help` the options of one of them. The names of the options cannot be shortened.

### ocre-image build

Makes a tar file with an image, for `ocre load`, `ocre-image push`, Docker or Podman. It prints the digest of the image.

Usage: `ocre-image build -t NAME [-o FILE] [OPTION...] FILE [ARGUMENT...]`

`FILE` is the WebAssembly file. In the image, it is in the directory `/`, with the same name. Each `ARGUMENT` is a default argument of the program, which `ocre run` can replace. The options must come before `FILE`, because everything after it is for the program.

| Option | What it does |
|--------|--------------|
| `-t NAME`, `--tag NAME` | The [name](../Images.md#names) of the image. It is always necessary. Without a tag in it, the tag is `latest`. A digest is not possible |
| `-o FILE`, `--output FILE` | The file for the image. Without it, or with `-`, this is the standard output, but not a terminal. The digest then goes to the standard error |
| `--need NAME:NEED` | Something that the program [needs](../../containers/ImageFormat.md#needs), such as `led:/dev/led=pin,out,optional`. Each one has another name. At most 32 |
| `--memory SIZE` | The memory that the container needs, such as `512K` or `2M`. The same as `--need memory:memory=SIZE` |
| `--capability NAME` | A [capability](../../containers/WritingContainers.md#capabilities) that it needs. The same as `--need NAME:capability=NAME`. In the name of the need, everything except a-z and 0-9 is a `-`, as in `ocre-shared-heap` for `ocre:shared_heap`. Add `,optional` if the program also works without it |
| `--runtime ENGINE/INTERFACE` | The only [runtime engine](../../containers/ImageFormat.md#the-runtime-engine) that can run it, such as `wamr/wasip1`. Usually not necessary |
| `--platform PLATFORM[=FILE]` | The [platform](../../containers/ImageFormat.md#platform). The default is `wasip1/wasm`. More than one makes an image for [several platforms](../../containers/BuildingImages.md#several-platforms): the ones with `=FILE` have their own program, and the others use the `FILE` at the end. If all of them have one, there is no `FILE` at the end, and no arguments |
| `-e NAME=VALUE`, `--env NAME=VALUE` | An environment variable. `ocre run -e` can replace it |
| `--volume PATH` | A directory where the program [writes](../../containers/ImageFormat.md#volumes) |
| `--file PATH=FILE` | Another file in the image, which the program can [only read](../../containers/ImageFormat.md#files-of-an-image). If `FILE` is a directory, this is everything in it |
| `--expose PORT` | A port of a server, such as `80` or `53/udp`. It is only information |
| `--version TEXT`, `--license TEXT`, `--source URL`, `--description TEXT` | Information for the user, in the usual [labels of OCI](https://github.com/opencontainers/image-spec/blob/main/annotations.md). The license is one of the names of SPDX, such as `Apache-2.0` |
| `--label NAME=VALUE` | Any other label. The name cannot begin with `org.project-ocre.` |
| `--compression none`, `--compression gzip` | If the layer is compressed. The default is `none`, because a board needs [more memory](../../containers/ImageFormat.md#layers) for the other one |
| `--artifact` | Makes a [Wasm OCI Artifact](../../containers/ImageFormat.md#what-ocre-reads), for other programs that only read this format. It has no settings. So of the ones above, only `-t`, `-o`, `--platform`, `--version`, `--license`, `--source` and `--description` are possible, and the program has no arguments |
| `--from FILE.toml` | Reads the options [from a file](#options-in-a-file) |
| `--sign-key FILE` | [Signs](../../containers/BuildingImages.md#sign-an-image) the image with this private key. `ocre-image` does not read the file: it gives its name to the program that signs |
| `--sign-with PROGRAM` | The program that signs: `openssl`, which is the default, or `cosign`. With `cosign`, `--sign-key` can be everything that it accepts as a key |
| `--output-storage DIR` | Writes the image into the [directory `images`](../../how-it-works/StateInformation.md#images) of Ocre, and not to a file. The builds of the firmware use it. It cannot be used together with `-o` |

These options can be used more than once: `--need`, `--capability`, `--platform`, `--env`, `--volume`, `--file`, `--expose` and `--label`.

If the image needs a protocol that is [experimental](../vfs/protocols/README.md#names-are-a-promise), or if it only runs on some processors, there is a line that begins with `Note:` in the standard error. The image is still made.

The same options and files always make the same image, with the same digest. With `--compression gzip`, this also needs the same version of zlib.

#### Options in a file

The file of `--from` is in the format TOML, and needs Python 3.11 or newer. The guide has [an example](../../containers/BuildingImages.md#options-in-a-file).

| Name in the file | Value |
|------------------|-------|
| `program` | A text: the `FILE` at the end of the command |
| `arguments` | A list of texts: each `ARGUMENT` |
| `need`, `capability`, `platform`, `env`, `volume`, `file`, `expose`, `label` | A list of texts, in the same form as for the option |
| `artifact` | `true` or `false` |
| The long name of any other option, without `--`, such as `tag` or `memory` | A text |

- Paths in it start in the directory of this file, and not in the current one.
- An option in the command replaces the one in the file. For a list, both are used.
- The file says what the image is, and not where it goes. So `output`, `output-storage` and `from` are not possible in it.

### ocre-image store

Writes images into the directory `images` of a [working directory](../../how-it-works/StateInformation.md) of Ocre, in the same way as `ocre load`. The builds of the firmware use it, for the images that are already there when a device starts for the first time. For each image, it prints a line, such as `Stored hello:1.0`.

Usage: `ocre-image store [--platform PLATFORM] DIR FILE...`

`DIR` is the directory `images`. It is created if it does not exist. Each `FILE` is as for [`ocre-image push`](#ocre-image-push).

| Option | What it does |
|--------|--------------|
| `--platform PLATFORM` | The platform to store, if an image has several. The default is `wasip1/wasm` |

Do not use it while Ocre uses this directory.

### ocre-image push

Sends all the images of a file to a registry. For each one, it prints its name with the digest, such as `ghcr.io/user/hello:1.0@sha256:...`.

Usage: `ocre-image push [--plain-http] [-u USER --password-stdin] FILE [NAME...]`

`FILE` is a file of `ocre-image build`, `ocre save`, or another program that writes the image layout of OCI. Without a `NAME`, each image goes to the name that it has in the file. With it, the image goes to all these names, and the one in the file is not used. This is only possible if there is only one image in the file. Each name must begin with a registry.

| Option | What it does |
|--------|--------------|
| `--plain-http` | Uses http and not https. Without it, only `localhost` and the addresses that begin with `127.` use http |
| `-u USER`, `--user USER` | The user for the registry. Only together with `--password-stdin` |
| `--password-stdin` | Reads the password from the first line of the standard input. Only together with `-u` |

Without `-u`, it uses what `docker login` or `podman login` has saved. It takes the first of these [files](#files) that has a password for the registry. It also works if the password is in a program for passwords, such as the keychain of macOS (`credHelpers` and `credsStore`). [Log in to push](../../containers/BuildingImages.md#log-in-to-push) explains the ways.

What the registry already has is not sent again. If the image has a signature, it is sent too.

### ocre-image serve

Is a registry that can only be read, until you press Ctrl-C. It is for [tests with a board](../../containers/BuildingImages.md#a-registry-for-tests), without an account.

Usage: `ocre-image serve [--address ADDRESS] [--port PORT] FILE...`

Each `FILE` is as for [`ocre-image push`](#ocre-image-push). For each image, it prints the command that downloads it, with the address of this computer:

```text
ocre pull --plain-http 192.168.1.10:5000/user/hello:1.0
```

| Option | What it does |
|--------|--------------|
| `--address ADDRESS` | Only listens on this address of the computer. Without it, on all of them |
| `--port PORT` | The port. The default is 5000 |

There is no encryption and no password. Everybody in the network can download the images while it runs, but nobody can change them.

## Exit status

| Value | Meaning |
|-------|---------|
| 0 | The command succeeded |
| 1 | The command failed. There is one line that begins with `ocre-image:` in the standard error, with the reason |
| 2 | The command is not written correctly, for example an option does not exist. The usage is in the standard error |
| 130 | The user ended the command with Ctrl-C. This is also the normal end of `ocre-image serve` |

A script must not look at the text of the messages, because it can change in any version.

## Errors

These are the messages that need an explanation. The other ones say which value is wrong, and how it has to look. If the reason comes from the system, such as `No such file or directory`, the name of the file is before it.

### If ocre-image build fails

If something is not right, no file is written.

| Message | What to do |
|---------|------------|
| `The image needs a name: -t NAME` | Add `-t` |
| `The WebAssembly file is missing` | Write the file at the end, after the options |
| `The image cannot be written to a terminal. Use -o FILE` | Do this, or use a pipe |
| `'...' is not a name for an image, such as ghcr.io/user/hello:1.0` | Check the [rules for names](../Images.md#names). For example, uppercase letters are only possible in the tag |
| `There is no 'docker.io/hello'. Its name is 'docker.io/library/hello'` | Use your own name in `docker.io`, such as `docker.io/user/hello` |
| `'hello.wasm' is a component (wasip2). Ocre runs modules: build it for wasip1` | Compile the program for `wasm32-wasip1` |
| `'hello' is a program for Linux, not WebAssembly`, or `'hello' is not a WebAssembly file` | Use the compiler of the [WASI SDK](../../containers/WritingContainers.md#build-an-image) |
| `'hello.aot' is a compiled file (AOT), so its platform needs the processor: for example --platform wasip1/arm/v8m=hello.aot` | Give its [platform](../../containers/ImageFormat.md#aot) |
| `'hello.wasm' is WebAssembly, so its platform is wasip1/wasm and not wasip1/arm/v8m` | Correct the platform, or give the compiled file |
| `Nothing uses 'hello.wasm', because each --platform has a file` | Remove the file at the end, or the `=FILE` of one platform. Arguments for the program are only possible with a file at the end |
| `The need 'led' is not valid: ...` | Correct it. [This](../../containers/ImageFormat.md#the-labels-of-a-need) is how to write a need |
| `The need 'led' has something that Ocre does not know: ...` | Check the spelling. The rest of the message has the known protocols, or the words of this one |
| `There are two needs with the name 'log'` | Give each need another name. Only the [protocol](../../containers/ImageFormat.md#several-needs-with-the-same-protocol) can be the same |
| `--env: 'MODE' is there twice` | Remove one of them. This is the same for `--volume`, `--file`, `--expose` and `--label` |
| `'org.project-ocre.x' belongs to Ocre. Use --need, --memory, --capability or --runtime` | These options write the labels of Ocre, and check the value |
| `The format of --artifact has no place for arguments, needs and other settings. Only --version, --license, --source and --description are possible` | Make a normal image, without `--artifact` |
| `The format of --artifact cannot say what a compiled file (AOT) needs` | The same |
| `--from needs Python 3.11 or newer` | Use a newer Python, or write the options in the command |
| `'hello.toml': there is no setting 'args'` | Check the [names](#options-in-a-file) |
| `SOURCE_DATE_EPOCH is not a number of seconds` | Correct this [variable](#environment), or remove it |
| `There is no program 'openssl', which has to sign the image` | Install it, or use `--sign-with cosign` |
| `'openssl' did not sign the image` | Its own message is in the lines before. Usually the password or the file of the key is wrong |
| `The key has to be of the type ECDSA P-256` | [Create one](../../containers/BuildingImages.md#sign-an-image) of this type |

### If ocre-image push fails

The images that were already sent stay in the registry. After you have corrected the reason, type the same command again.

| Message | What to do |
|---------|------------|
| `'hello:1.0' has no registry. Give the full name after the file, such as ghcr.io/user/hello:1.0` | Do this |
| `The image in 'hello.tar' has no name. Give it after the file` | The same |
| `'all.tar' has 2 images. Other names are only possible for one` | Push without names, or make one file for each image |
| `ghcr.io needs a login. Use 'docker login ghcr.io' or 'podman login ghcr.io', or give -u USER --password-stdin` | [Log in](../../containers/BuildingImages.md#log-in-to-push) |
| `The login failed: ghcr.io answered ...` | The user or the password is wrong, or the token has expired |
| `The upload failed: ghcr.io answered ...` | With 401 or 403, the user cannot write there: check the name of the image, and if the token has the permission to write. For another number, the rest of the message has the reason of the registry |
| `The login for ghcr.io in '...' cannot be read: ...` | The file is damaged, or the program for passwords has failed. Log in again |
| `-u USER and --password-stdin are only possible together` | Use both, or none of them |
| `Cannot connect to 192.168.1.10:5000: ...` | Check the network and the address. If the message says that the server has no encryption, use `--plain-http` |
| `ghcr.io wants to continue without encryption, at '...'` | The registry is not configured correctly. Nothing was sent there |
| `'hello.tar' is not a tar file with an image`, or `'hello.tar' has no index.json, so it is not an image in the OCI format` | Give a file of one of [these programs](../Images.md#load-an-image-from-a-file), and not the `.wasm` file |
| `'hello.tar' is damaged: ...` | Make the file again |

### If ocre-image serve fails

| Message | What to do |
|---------|------------|
| `Cannot use the port 5000: ... Choose another one with --port` | Do this. On macOS, AirPlay uses the port 5000 |
| `The images have no names` | Build the image with `-t` |
| `Two images have the name user/hello:1.0` | The names are without the registry here. Serve one file after the other |

The messages about the file are the ones of [`ocre-image push`](#if-ocre-image-push-fails). If the device cannot connect, check the firewall of your computer.

## Environment

| Variable | What it is |
|----------|------------|
| `SOURCE_DATE_EPOCH` | The time that is written in the image, in seconds since 1970. Without it, this is `1970-01-01`, so that the time does not change the digest |
| `REGISTRY_AUTH_FILE`, `XDG_RUNTIME_DIR`, `XDG_CONFIG_HOME`, `DOCKER_CONFIG` | Where the [files](#files) with the passwords are, as for Podman and Docker |
| `http_proxy`, `https_proxy`, `no_proxy` | The proxy for `ocre-image push` |
| `SSL_CERT_FILE` | A file with the certificates that are trusted for https, for example if your registry has its own certificate authority |

## Files

`ocre-image push` looks for the password in these files, in this order:

| Path | Who writes it |
|------|---------------|
| The one in `REGISTRY_AUTH_FILE` | `podman login` |
| `$XDG_RUNTIME_DIR/containers/auth.json` | `podman login` on Linux |
| `~/.config/containers/auth.json` | `podman login` on other systems |
| `~/.docker/config.json` | `docker login` |

It never writes to them. It does not use the passwords of [`ocre login`](ocre.md#ocre-login), which are for downloads.

## Examples

```sh
# Build an image, and run it on this computer
ocre-image build -t hello:1.0 -o hello.tar hello.wasm
ocre load hello.tar
ocre run --rm hello:1.0

# The same without a file
ocre-image build -t hello:1.0 hello.wasm | ocre load

# Push an image with two tags
ocre-image build -t ghcr.io/user/hello:1.0 -o hello.tar hello.wasm
ocre-image push hello.tar ghcr.io/user/hello:1.0 ghcr.io/user/hello:latest

# Give it to a board in the same network
ocre-image serve hello.tar
```

## See also

- [Building images](../../containers/BuildingImages.md), the guide, also with a Containerfile
- [Image format](../../containers/ImageFormat.md), with all the rules for needs and platforms
- [`ocre`](ocre.md), the command that runs the images
