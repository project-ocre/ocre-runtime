<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Images

This page is for anyone who runs containers. It explains how to get images, what their names mean, and what to do if one is refused. The commands have all their options in the page of [`ocre`](cli/ocre.md#images).

If you know Docker or Podman, also check [what is different](DifferencesFromDocker.md). To make an image, check [Building images](../containers/BuildingImages.md).

## What an image is

An image is a normal [OCI image](../containers/ImageFormat.md), so every registry can store it, such as `ghcr.io` or Docker Hub. It has three things:

- **The program:** a WebAssembly file, such as `/app.wasm`.
- **Other files,** if the program needs some, such as the pages of a web server. The program opens them at their path, such as `/web/index.html`, and [can only read them](../containers/ImageFormat.md#files-of-an-image).
- **Settings:** the default arguments, the environment, and [what the program needs](#what-an-image-needs) from outside.

A container is created from an image. There can be many containers of the same one.

```sh
ocre run --rm ghcr.io/project-ocre/samples/hello-world:0.9
```

This downloads the image if it is not here yet, creates a container, and runs it. The next time, it uses the image that is here. An image can also come [from a file](#load-an-image-from-a-file).

The name is long, but you can [give it a short one](#give-a-long-name-a-short-one).

Ocre only runs programs in WebAssembly. An image with a program for Linux, as most of the ones on Docker Hub, is [refused](#if-an-image-is-refused) before anything large is downloaded.

## Give a long name a short one

`ocre image tag` gives an image that is here one more name. For example, this is `hello` for a sample of Ocre:

```sh
ocre pull ghcr.io/project-ocre/samples/hello-world:0.9
ocre image tag ghcr.io/project-ocre/samples/hello-world:0.9 hello
ocre run hello
```

Both names are the same image, and it is stored only once. `hello` is a [local name](#full-names-and-local-names). The new name can also be a full one.

**The short name does not follow the long one.** It stays at this version. If you pull or load a newer version with the long name, only the long name gets it. To move the short name too, type the command with `tag` again. Until then, both versions are here and need space.

The short name is only on this device, and Ocre never downloads it, unless there is a [default registry](#a-default-registry) with an image of this name. So in a script for several devices, use the long name.

## Names

```text
ghcr.io/user/hello:1.0
ghcr.io/user/hello@sha256:4f1d6c1fb1a6b7e3a5d0a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f6
```

| Part | Here | Rules |
|---|---|---|
| Registry | `ghcr.io` | The name or the address of the server. It can have a port, as in `192.168.1.10:5000`. An IPv6 address has brackets: `[fd00::1]:5000` |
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

**Ocre never guesses a registry.** Docker completes `hello` to `docker.io/library/hello`, and Ocre does not, unless you choose a [default registry](#a-default-registry). Without it, a local name is only for an image that you have [loaded](#load-an-image-from-a-file) or [named yourself](#give-a-long-name-a-short-one), so it is never downloaded:

```text
Failed to create container: There is no local image 'hello:1.0'. To download one, give the full name, such as ghcr.io/user/hello:1.0
```

For an image of Docker Hub, write the full name, such as `docker.io/user/hello:1.0`. Images without a user are in `library`: `docker.io/hello` is refused: `There is no 'docker.io/hello'. Its name is 'docker.io/library/hello'`.

If there is no image with the local name `hello:1.0`, and none with the name of your [default registry](#a-default-registry), Ocre also looks for the names that Docker and Podman use in their files: `docker.io/library/hello:1.0` and `localhost/hello:1.0`. If both are there, it does not choose: `'hello:1.0' can be 'docker.io/library/hello:1.0' or 'localhost/hello:1.0'. Write the complete name`.

### A default registry

You can choose one registry for the names without one. Add `default` to its line in the [file `registries`](#certificates-mirrors-and-http):

```text
docker.io=default
```

Then `ocre pull hello` downloads `docker.io/library/hello`, and `ocre run user/hello` runs `docker.io/user/hello`, as with Docker. The image has the full name, and every command also finds it with the short one.

If all your images have the same start, add it as the value. With this line, `ocre run hello-world:0.9` runs `ghcr.io/project-ocre/samples/hello-world:0.9`:

```text
ghcr.io=default=project-ocre/samples
```

| Rule | Reason |
|---|---|
| Only one line can have it | It must be clear where an image comes from. With two, all the downloads fail, and the message has both names |
| An image that you have loaded or named `hello` yourself comes first | `ocre run hello` then uses it, also with `--pull always`. `ocre pull hello` still downloads the other one, but only with its full name |
| `localhost/hello` is never completed | Podman gives such names to what it builds |

There is no default registry if you do not choose one. Whoever can write to it decides what a short name runs, so use one that you trust.

### Use a digest

Each command that takes an image which is already here also takes its digest, as `sha256:` and at least the first 12 digits. This is the only way for an image that has no name anymore:

```sh
ocre image inspect sha256:4f1d6c1fb1a6
```

So `sha256` cannot be a local name.

## Download an image

`ocre run` and `ocre create` download an image that is not here. To download it before, or to get the newest version of a tag, use `ocre pull`:

```sh
ocre pull ghcr.io/user/hello:1.0
```

It prints the digest of the image. If the image is already here, it asks the registry if the tag has moved, and only downloads what is new.

With `--pull`, you choose what `ocre run` and `ocre create` do:

| Option | What it does |
|---|---|
| `--pull missing` | Downloads the image if it is not here. This is the default |
| `--pull always` | Asks the registry each time, as `ocre pull`. If the registry does not answer, the container is not created |
| `--pull never` | Never downloads |

A local name is never downloaded, also not with `always`, unless there is a [default registry](#a-default-registry). And even then, an image that is already here with exactly this name comes first.

- A container that exists never downloads anything, also not when it starts again. Check [what happens](#a-new-version-of-an-image) if you download a new version of its image.
- If the connection is lost, Ocre connects again and continues where it was, up to 5 times for each part of the image. If this does not help, or if the server is [too slow](cli/ocre.md#ocre-image-pull), the download fails, and the next one starts at the beginning.
- If the download fails, the image that was here before stays.

### A registry without https

Ocre always uses https. It only uses http for this computer, which is `localhost`, `[::1]` and every address `127.x.x.x`, and with this option:

```sh
ocre pull --plain-http 192.168.1.10:5000/hello:1.0
```

Everybody in the network can then change the image. If you are logged in to this registry, they can also read the password, because Ocre sends it without encryption. `ocre run` does not have this option, so pull the image first.

To always use http for a registry, write it in the [file `registries`](#certificates-mirrors-and-http).

[`ocre-image serve`](../containers/BuildingImages.md#a-registry-for-tests) is such a registry, for an image that you have just built.

### A private registry

Log in once. Then `ocre pull` and `ocre run` can read your private images:

```sh
ocre login ghcr.io -u USER
```

It asks for the password. In a script, give the password on the standard input, so that nobody sees it in the list of processes:

```sh
ocre login ghcr.io -u USER --password-stdin < password.txt
```

**Use a token that can only read,** and not your own password. For `ghcr.io`, it is a token of GitHub with the permission `read:packages`. Ocre saves it without encryption in the file `auth.json` of the [working directory](../how-it-works/StateInformation.md). On Linux, only the user that runs Ocre can read this file. On a board, everybody who can read the flash or use the shell can.

`ocre logout ghcr.io` removes it.

On Linux, Ocre also uses what `podman login` and `docker login` have saved: first its own file, then `$XDG_RUNTIME_DIR/containers/auth.json`, and then `~/.docker/config.json`. If one of these files is damaged, there is a warning with its name, and Ocre uses the other ones. It cannot use a password that is in a program for passwords (`credHelpers` and `credsStore`), or a login for only a part of a registry, such as `ghcr.io/user`. The daemon runs as another user, so it only knows what was saved with `ocre login`.

### Certificates, mirrors and http

The file `registries` has what is special about a registry, with one line for each:

```text
registry.example.com=ca=/etc/ocre/example.pem
docker.io=mirror=registry.example.com/hub
192.168.1.10:5000=plain-http
```

| Option | What it does |
|---|---|
| `ca=FILE` | Also trust the certificates in this file, in the PEM format, but only for this registry. Ocre then uses https for it, also for `localhost` |
| `mirror=NAME` | First ask this registry for the image. If it does not have a part of it, does not answer, or sends wrong data, ask the real one for this part. The value is the name of the registry, and maybe a path, without `https://`. With the example, `docker.io/user/hello` is looked for in `registry.example.com/hub/user/hello`. The image keeps its own name |
| `plain-http` | Use http, as with the option `--plain-http`. This is the only way for `ocre run` |
| `default` or `default=PATH` | Use this registry for the [names without one](#a-default-registry). Only one line can have it |

Several options are separated by a comma, and `,`, `=` and `\` in a value have a `\` before them, as in the option [`-D`](vfs/Mounting.md#the-option). A line that begins with `#` is a comment.

| System | Where the file is |
|---|---|
| Linux | `/etc/ocre/registries`. If you have built Ocre yourself, without [`OCRE_SYSTEM_PATHS`](../building/Linux.md#build-options), `src/ocre/etc/ocre/registries` in the current directory of the program that downloads: where you have started `ocred` for the daemon, and where you start `ocre` for daemonless |
| NuttX and Zephyr | `registries` in the working directory, such as `/data/ocre/registries` |

Ocre reads the file for each download, so a change needs no restart. If a line is not valid, all the downloads fail, and the message has the number of the line: `Line 2 of '/etc/ocre/registries' is not valid: 'docker.io'`.

On Linux, Ocre also trusts the certificate in `/etc/containers/certs.d/REGISTRY/ca.crt`, which Podman uses, and the ones of [`SSL_CERT_FILE`](cli/ocre.md#trust-other-certificates-on-linux). For a daemon, the user `ocre` must be able to read all these files.

A mirror can give another image for a tag, so only use one that you trust.

## Load an image from a file

An image can also be a file. For this, no registry is necessary:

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
| skopeo | `skopeo copy --preserve-digests docker://NAME oci-archive:hello.tar:NAME` |

`ocre load` reads the standard input if there is no file. It also downloads a file, with http or https:

```sh
ocre load < hello.tar
ocre load http://192.168.1.10:8000/hello.tar
```

- **The name is in the file.** If it has none, or if you want another one, use `-t NAME`.
- If there is already an image with this name, the new one takes the name. Check [what happens with the old one](#a-new-version-of-an-image).
- If the file has several images, all of them are loaded. Then `-t` is not possible.
- If the image has several platforms, only the one that this Ocre runs is stored. `--platform` chooses another one. If several of them fit, for example a program for `wasip1/wasm` and one that is compiled for this processor, there has to be space for all of these until the end. Then only one stays.
- A file of `ocre save` and `ocre-image` begins with the list of its content. So Ocre only stores what it needs, and knows immediately if [the space](#the-space) is not enough. The files of Docker have this list at the end. From the standard input or a URL, Ocre has to store everything first, and then removes what it does not need.

### To a device

| Way | NuttX | Zephyr |
|---|---|---|
| `ocre -H tcp://... -K ocre.key load hello.tar`, on your computer, with the [remote control](RemoteControl.md) | Yes | Yes |
| `ocre load http://.../hello.tar`, from a web server on your computer | Yes | Yes |
| Copy the file with [`scp`](RemoteShell.md#nuttx), and then `ocre load /data/hello.tar`. This needs the space twice, until you remove the file | Yes | No |
| `ocre load /SD:/hello.tar`, from an SD card or another disk that is mounted | Yes | Yes |
| [In the firmware](../building/samples/firmware.md) | Yes | Yes |

If the device cannot reach the registry, your computer can download the image for it. An image can have a [compiled program](../containers/WritingContainers.md#aot-images) for each kind of processor, and Ocre only stores the one for your computer. So say which one the device needs, for example for an Arm Cortex-M33:

```sh
ocre pull --platform wasip1/arm/v8m ghcr.io/user/hello:1.0
ocre save -o hello.tar ghcr.io/user/hello:1.0
ocre image rm ghcr.io/user/hello:1.0
ocre -H tcp://192.168.1.20 -K ocre.key load hello.tar
```

Your computer cannot run this image, so the third command removes it again. Ocre only keeps an image for one platform: if you already have the one for your computer, the first command says so, and you have to remove it before. `ocre create` and `ocre run` do not have the option, because a container always runs where it is created.

## A new version of an image

- **A container keeps its image.** If you pull or load a new version, the containers that exist still have the old one, also after a restart. To update, remove the container and create it again.
- The new version takes the name. The old one stays without a name, also if no container uses it, and needs space. To remove all of these, use [`ocre image prune`](#remove-an-image). To remove only one, use [its digest](#use-a-digest).
- If it fails, the image that was here before stays, and nothing is left of the new one. If a file has several images, the ones before it are already stored.

### The space

If you update an image, there must be space for both versions, because the old one stays until the new one is complete.

Ocre compares the space with what is free before it stores the large parts: `There is not enough space. The image needs 512 KB, and 300 KB are free`. For a file, this is only possible if it begins with the list of its content.

On Linux, Ocre also reserves the space for each part before it writes it, so nothing else can take it. The file systems of NuttX and Zephyr cannot do this, and some of Linux neither. If the space ends later, Ocre removes what it has written, and the message has the reason of the system: `The image cannot be stored: No space left on device`. A compressed image needs more space than the registry says, so this can happen even if the first comparison was right.

On NuttX and Zephyr, the program must also fit in the memory. Each container needs a free block that is as large as the program. If there is none now, `ocre pull` and `ocre load` only give a warning, because there can be one later: `The program has 312 KB, and no free block of memory is large enough`. `ocre create` and `ocre run` fail with the same text.

## Save an image

This writes one or more images to a file, for `ocre load`, Docker, Podman or a registry:

```sh
ocre save -o hello.tar ghcr.io/user/hello:1.0
```

Without `-o`, it writes to the standard output, but not to a terminal.

With the [remote control](RemoteControl.md#images), the file is on your computer, and the image comes from the device.

- The digest stays the same.
- The file only has the platform that is here, but its list still names the others. It also has the signatures of the image. Some tools refuse such a file. For Podman, use `podman pull oci-archive:hello.tar:1.0`, with the tag at the end, and not `podman load`.
- If the image was compressed, Linux keeps the compressed file for this. A board has no space for it, and refuses: `The layers were compressed. Build the image with 'compression=uncompressed' to save it`.

**Docker needs the [containerd image store](https://docs.docker.com/engine/storage/containerd/)** for images with WebAssembly. A new installation of Docker 29 uses it. The older image store refuses all images that are not for Linux or Windows.

**Docker only finds an image whose name has a registry.** It loads one with the name `hello:1.0`, but `docker run hello:1.0` then does not find it. So use a full name if the file is for Docker. Podman finds both.

To send it to a registry, use [`ocre-image push`](../containers/BuildingImages.md#push-it-to-a-registry), or `skopeo copy oci-archive:hello.tar:1.0 docker://ghcr.io/user/hello:1.0`. Ocre itself has no `push`.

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

`<none>` is an old version that has lost its name. It stays until you [remove it](#remove-an-image). `CREATED` is what the image says. `ocre-image` writes `1970-01-01`, so that the same files always make the same image.

`ocre image inspect` shows everything that an image says, also before you run it:

```sh
ocre image inspect ghcr.io/user/hello:1.0
```

```text
name: ghcr.io/user/hello:1.0
signature: /etc/ocre/trust/my-company.pem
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
| `The image needs 'connection' in '/dev/server', and the driver 'net' gives 'network,connect,listen,udp' ('server')` | Use a driver of this [protocol](vfs/protocols/README.md#the-protocols). The last word is the name of the need |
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

With `:ro`, it cannot write there either: `The container cannot write in '/data', because it is mounted with 'ro'`. This is only right for a container that never changes anything, such as a second one that reads the files of the first one.

If the image already has files there, for example an empty database, a new or empty volume gets a copy of them. With `:ro`, nothing is copied: the container reads the files from the image, as long as the volume is empty. With `-v`, the files stay when the container is removed. With `-k filesystem`, they are deleted with it. Ocre never creates a volume without a name, as Docker does. [Volumes](../containers/ImageFormat.md#volumes) has the details.

## If an image is refused

An image that Ocre cannot run is refused when it is pulled or loaded. These are the messages. If a download fails because of the network or the registry, check [this list](cli/ocre.md#if-a-download-fails) instead.

| Message | What to do |
|---|---|
| `The image has linux/amd64 and linux/arm64. Ocre runs: wasip1/wasm, wasip1/wasm/lime1` | The image is not for WebAssembly, or not for this Ocre. Look for another one, or [build it](../containers/BuildingImages.md) |
| `'/hello' is a program for Linux, not WebAssembly` | The image says that it is WebAssembly, but it is not. Tell the author |
| `'/hello.wasm' is a component (wasip2). Ocre runs modules: build it for wasip1` | For example, use the target `wasm32-wasip1` and not `wasm32-wasip2` |
| `The image does not say which program to run. Add to the Containerfile: ENTRYPOINT ["/hello.wasm"]` | Do this, and build the image again |
| `The image runs a shell, '/bin/sh -c'. Write the entrypoint as a list: ENTRYPOINT ["/hello.wasm"]` | The same. Without the brackets, Docker adds a shell, and there is none |
| `The image has no file '/hello.wasm'. It has: '/app/hello.wasm'` | Correct the path in `ENTRYPOINT` or in `COPY` |
| `The image has too many files. This Ocre can use 256` | Put fewer files in it, or build the firmware with a larger limit, for [NuttX](../building/application/NuttxConfiguration.md#images) or [Zephyr](../building/application/ZephyrConfiguration.md#images) |
| `The image is not signed, and this Ocre only accepts signed images` | Ask the author for a signed image, or [sign it](SignedImages.md#sign-an-image) with your own key |
| `Only signed images are accepted, but there is no key in '/etc/ocre/trust'` | [Add a key](SignedImages.md#trust-a-key), or start Ocre without the option for signed images only |
| `The image is signed with a key that this Ocre does not trust` | Check where the image comes from. If you trust the author, [add the key](SignedImages.md#trust-a-key). A key of the type P-256 [does not work](SignedImages.md#create-a-key-pair) |
| `Layer 1 is compressed with zstd. Build the image with 'compression=gzip' or 'compression=uncompressed'` | Do this. It is an option of the [output](../containers/BuildingImages.md#with-a-containerfile). A firmware can also be built without gzip, for [NuttX](../building/application/NuttxConfiguration.md#images) and for [Zephyr](../building/application/ZephyrConfiguration.md#images). The message is then nearly the same |
| `Layer 1 has the type '...', which Ocre does not read` | The image is in another format. For example, a component (WASI preview 2) can have its own type. Look for another image, or [build it](../containers/BuildingImages.md) |
| `This is not an image of a container, but '...'` | A registry can also store other things, such as signatures. Check the name |
| `There is no runtime engine 'wasmtime/wasip1'` | The image was made for exactly this engine. The message comes when the container is created. `-r` with another one tries it anyway |
| `The program is compiled for 'wamr-7', and this Ocre runs 'wamr-6'. Compile it again with the compiler of this version` | This is an [AOT](../containers/WritingContainers.md#aot-images) image for another version of Ocre |
| `The need 'led' is not valid: 'Pin' is not the name of a protocol` | The [label](../containers/ImageFormat.md#the-labels-of-a-need) has a mistake. Tell the author |
| `The image is not valid: a volume is not the absolute path of a directory` | A path in `VOLUME` must begin with `/`, and cannot be `/` or have `..`. Tell the author |
| `The file is not valid: it has the old format of Docker. Save it with Docker 25 or later, or with 'podman save --format oci-archive'` | Do this |
| `The image in the file has no name. Give it one with '-t NAME'` | Do this |
| `The file is not valid: it is a WebAssembly file, and not an image. To make one: ocre-image build -t hello -o hello.tar FILE.wasm` | [Convert it](../containers/BuildingImages.md#convert-a-compiled-wasm-file), and load the file `hello.tar` |
| `'https://example.com/hello.tar' is a URL, not the name of an image. To load a file from there: ocre load https://example.com/hello.tar` | `ocre pull` is only for registries |
| `The image is not valid: ...` | It is damaged, or larger than the [limits](../containers/ImageFormat.md#limits) |
| `Image 'sha256:...' is damaged. Load it again, or remove it` | An image that is here cannot be read. The others are not affected. Load the same file again, or [remove the image](#remove-an-image) with this digest |
| `Somebody has removed the image in the meantime. Load it again` | The image was already here, so its parts were not stored again. But it was removed before the end of the file |

If the program needs instructions that the runtime engine does not have, or functions that it does not know, the image can be stored, but no container is created. The message then comes from the runtime engine.

## Only run signed images

By default, Ocre runs all images. With an option, it refuses every image that a key of yours has not signed. [Signed images](SignedImages.md) explains how to sign, how to trust a key, and how to turn this on.

## Security

- An image is only as safe as its author. A container cannot leave its limits, but it can misuse what you give to it. The program of an [AOT image](../containers/WritingContainers.md#aot-images) is native code, and has no such limits. To get the normal program of the image, use `--platform` with its platform, for example `--platform wasip1/wasm`. Some images only have `wasip1/wasm/lime1`.
- https protects the download. Ocre compares each file with its digest before it is stored, so an error in the network does not go unnoticed. It does not read the image again for each start. If the storage gets damaged later, remove the image and load it again.
- The files of an image cannot damage your system: Ocre reads them from the layer. It only copies files into a [volume](#volumes-of-an-image) or the directory of a container, and nothing of them can be outside of it.
- To be sure that you always get the same image, use its [digest](#names).
- To be sure who made it, use [signatures](SignedImages.md).
