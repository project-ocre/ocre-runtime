<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Differences from Docker and Podman

This page is for anyone who knows Docker or Podman. It has everything that is different in Ocre: the images, the files, the commands, and the reason if it is not clear. Everything that is not here works as you know it.

Where the two are different from each other, the tables say which one is meant.

## In short

- The images have the same format, and come from the same registries. But the program in them is a WebAssembly file, such as `/app.wasm`, and not a program for Linux.
- The files of an image are not a system: there is no shell, no `/bin` and no `/etc`. A container runs one program of the image.
- An image can say what it [needs](Images.md#what-an-image-needs). Ocre checks this before the container is created.
- A container has nothing from outside: no network, no files and no environment of the host, until you give it.
- Ocre only completes a name with a registry if you choose [one](Images.md#a-default-registry).

## What an image can contain

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| Platform | `linux/amd64`, `linux/arm64` and others | `wasip1/wasm`, `wasip1/wasm/lime1`, and [compiled programs](../containers/ImageFormat.md#aot) for the processor. `linux/...` is refused before the download | Build the program for `wasip1/wasm` |
| A component (WASI preview 2) | `crun` decides | Refused | Build a module, with the target `wasm32-wasip1` |
| An image of `FROM alpine` or another system | Usual | Refused, because its platform is `linux/...` and its program is not WebAssembly | Use `FROM scratch` |
| Programs in an image | Any number, and one can start another one | Any number, but a container only runs one | Create a container for each program, with `--entrypoint` |
| Other files in an image | Yes | Yes, at most 4096 on Linux and 256 on a board | |
| Layers with zstd | Yes | Refused | `compression=gzip`, or `uncompressed` for boards |
| Layers with gzip | Usual | Yes. On a board, they need more memory, and cannot be saved | `compression=uncompressed` |
| Wasm OCI Artifact, as from `wkg` or `oras` | `podman load` refuses it | Yes, without settings | |
| Entrypoint without brackets, `ENTRYPOINT hello` | Runs with `/bin/sh -c` | Refused, because there is no shell | `ENTRYPOINT ["/hello.wasm"]` |
| Size | No limit for the config | [Limits](../containers/ImageFormat.md#limits) for everything | |

## Settings of an image

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| `CMD` and arguments of `run` | The arguments replace `CMD`. Without `ENTRYPOINT`, the first one is the program | The same | |
| `ENTRYPOINT` | `--entrypoint` replaces it, and `CMD` is then ignored | The same | |
| `--entrypoint` with a list in JSON | Possible, to give arguments too | One word, as in Docker | Write the arguments after the name of the image |
| A program without a `/` | Looked for in the directories of `PATH` | It is relative to `WORKDIR` | Write the complete path |
| `ENV` | `-e` replaces it | The same | |
| Variables that the engine adds | `HOME`, `HOSTNAME`, `container` and others | None | |
| `argv[0]` | The first word of `ENTRYPOINT` | The same | |
| `WORKDIR` | The current directory of the program | Only used to find the program. If it is not `/`, there is a warning | Use absolute paths in the program |
| `USER`, `--user` | The user in the container | Ignored in the image. There is no option, because WASI has no users | |
| `STOPSIGNAL` | Any signal | Only `SIGTERM`. Another one gives a warning | |
| `EXPOSE` | Information, and the ports for `-P` | Only information. There is no `-P` | |
| `HEALTHCHECK` | Runs a command in the container | Ignored, because only one program can run in it | |
| `ONBUILD` | Used by the next build | Ignored | |

## Files and volumes

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| Files of the image | The container can change them. The changes are lost with the container | Read-only. A write fails with `EROFS` | `VOLUME`, with `-v` or `-k filesystem` |
| Files that are not in the image | The container can write everywhere | Nothing can be written | `-v`, or `-k filesystem` for its own directory |
| Links in the image | Yes | Yes, at most 8 one after the other | |
| Devices and named pipes in the image | Yes | Refused | [Drivers](vfs/README.md) |
| `-v NAME:/data`, with or without `VOLUME /data` | A new or empty volume gets a copy of the files of the image | The same | |
| `VOLUME /data` without `-v` | Creates a volume with a random name, which often stays when nobody needs it anymore | Creates nothing, so that forgotten volumes do not fill the flash of a device. There is a warning, and `/data` is read-only | `-v NAME:/data`, or `-k filesystem` |
| `-v /data`, without a name | Creates a volume with a random name | An error, because nobody finds such a volume again | `-v NAME:/data`, or `-k filesystem` |
| `VOLUME /data` with `-k filesystem` | There is no such option | Its own copy for the container, which is deleted with it | |
| `-v NAME:/web:ro`, and the volume is empty | It gets a copy of the files of the image | Nothing is copied, to save space. The container reads the files [directly from the image](cli/ocre.md#volumes) | |
| `-v` on `/` | Not allowed | The same | [`-D /=bind,src=...`](vfs/drivers/bind.md) |
| `-v /srv/data:/data`, and `/srv/data` does not exist | Podman: an error. Docker: creates it | An error | Create it first |
| Options of `-v` | `ro`, `rw`, `z`, `Z`, `U` and others | Only `ro` | |
| Owner and permissions | In the image and in the volumes | A container does not see them. On Linux, the user of Ocre must have the permission | [Mount a directory](Packages.md#mount-a-directory) |
| `--device /dev/...` | Gives a device | There is no such option | `-v /dev/ttyUSB0:/dev/device`, or a [driver](vfs/README.md) |
| `--tmpfs` | A directory in the memory | There is no such option | `-k filesystem` with `--rm` |
| `cp`, `diff`, `commit`, `export` | Yes | They do not exist | Use a volume |

## Network

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| Network without any option | Its own network | None | The [drivers](vfs/README.md#the-drivers) for one server or one port, or `-k networking` |
| `-p 8080:80` | Gives a port of the host to the container | There is no such option. The container uses the ports of the device directly | `-D /net/web=tcp_server,port=8080`. In the program, open this path |
| `--network`, and names of other containers | Yes | They do not exist | [`stream`](vfs/drivers/stream.md) and [`pipe`](vfs/drivers/pipe.md) connect containers without a network |

## What only Ocre has

| | Ocre | The same image in Docker or Podman |
|---|---|---|
| Needs, in the labels `org.project-ocre.need.*` | Checked when the container is created. If something required is missing, or [does not fit](Images.md#if-the-driver-does-not-fit), it is not created | They are only labels, so nothing is checked |
| `--no-need NAME` | Switches a need off | An error, because the option does not exist |
| [Automatic mounts](../containers/ImageFormat.md#automatic-mounts) of `null`, `random`, `timer` and `timerfd` | The files are there without an option | They do not exist, except `/dev/null` and `/dev/random` |
| `-D`, for virtual files such as a timer, a pin or a server | [Drivers](vfs/README.md#the-drivers) | They do not exist |
| The runtime engine, in the label `org.project-ocre.runtime` and with `-r` | Chooses the engine in Ocre | Only a label. `--runtime` chooses another program, such as `crun-wasm` |

## Names

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| `pull hello` | Docker: `docker.io/library/hello`. Podman: asks, or looks in a list of registries | An error, with an explanation, unless you choose a [default registry](Images.md#a-default-registry) | Write the full name, or choose Docker Hub as the default |
| `docker.io/hello` | The same as `docker.io/library/hello` | Refused, and the message has the right name | `docker.io/library/hello` |
| The name of an image that was built or loaded as `hello:1.0` | Podman: `localhost/hello:1.0`. Docker: `docker.io/library/hello:1.0` in its files | `hello:1.0`. The two others are found too, if they are here | |
| An image that `ocre-image` or `ocre save` has written with the name `hello:1.0` | Podman: `localhost/hello:1.0`. Docker: loads it, but does not find it | `hello:1.0` | For Docker, use a full name |
| A name without a tag | `latest` | The same | |
| `localhost/hello` | A local name in Podman | The same | |
| ID of an image | The digest of its config | There is none. [The digest of the image](Images.md#use-a-digest) takes its place | `sha256:` and at least 12 digits |

## Commands

These exist in both, and the table has what is different: `run`, `create`, `start`, `stop`, `kill`, `pause`, `unpause`, `wait`, `ps`, `rm`, `logs`, `attach`, `images`, `pull`, `load`, `save`, `volume ls` and `volume rm`.

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| `run --name NAME` | The name of the container | `-n NAME` | |
| `run -it` | A terminal in the container | There is no `-t`. Without `-d`, a container always has the input of the command | |
| `run -d -i` | Keeps the input open | The same | |
| `ps` | Only the containers that run. `-a` shows all of them | Always all of them. `-a` is possible, but changes nothing | |
| `start` | Returns at once, except with `-a` | If the container was created without `-d`, waits until it ends, and returns its exit status | Create it with `-d` |
| `start`, `stop`, `kill`, `pause`, `unpause`, `wait`, `rm` | Take several containers | Take one | A loop in the shell |
| `kill -s SIGNAL` | Sends any signal | There is no `-s` | `ocre stop` sends `SIGTERM` |
| `logs` | `--tail`, `--since`, `-t` and others | Only `-f` | |
| `attach` | Ctrl-P and then Ctrl-Q leaves the container running | Ctrl-X and then D. Ctrl-C kills the container | `--detach-keys ctrl-p,ctrl-q` |
| `COMMAND --help` | Shows the help of the command | An error | `ocre help`, or `man ocre` on Linux |
| `rm -f` | Kills the container first | There is no `-f` | `ocre kill`, then `ocre rm` |
| `rmi` | Removes an image | `ocre image rm` | |
| `tag` | Gives an image another name | `ocre image tag` | |
| `inspect` | A container or an image, as JSON | `ocre image inspect`, as text. There is none for a container | `-f FIELD` prints one field |
| `ps --format`, `images --format` | A template | There is no such option | [`--porcelain`](cli/ocre.md#output-for-programs) |
| `images -q` | Prints the IDs | Prints the names, or the digest if an image has none | |
| `build` | Builds an image | There is no such command | [`ocre-image build`](cli/ocre-image.md), or `podman build` |
| `push` | Sends an image to a registry | There is no such command | [`ocre-image push`](../containers/BuildingImages.md#push-it-to-a-registry), or `podman push` |
| `exec` | Runs another program in the container | There is no such command, because only one program can run in a container | |
| `restart`, `rename`, `stats`, `top`, `events` | Yes | They do not exist | `ocre stop`, then `ocre start` |
| `volume create` | Creates a volume | There is no such command. `-v NAME:/PATH` creates it | |
| `image prune` | `-a` also removes the images with a name. It asks before | The same, but it does not ask. `-n` only shows what it would remove | |
| `--restart` | `no`, `on-failure`, `always`, `unless-stopped` | The same, but all except `no` only together with `-d`, and not with `--rm` | |
| `--memory`, `--cpus` and other limits | Yes | They do not exist | The [program itself](../containers/WritingContainers.md#memory) can have a maximum memory |

### Pull, load and save

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| `pull` for another platform | `--platform` | The same. There is only one platform of an image at a time | |
| `--pull` of `run` and `create` | `missing`, `always`, `never`. Podman also has `newer` | `missing`, `always`, `never` | |
| `--pull always`, and the registry does not answer | An error | The same | |
| A registry without https | Podman: `--tls-verify=false`. Docker: in its configuration | `ocre pull --plain-http`. `run` and `create` do not have it | |
| `load` for another platform | There is no such option | `--platform`. There is only one platform of an image at a time | |
| `load` from a URL | Podman: with `-i URL`. Docker: not possible | `ocre load URL`, with http and https | |
| `load` of a file with a layer that is not compressed | Yes | The same | |
| `load` of the older format of `docker save` | Yes | Refused | `podman save --format oci-archive`, or Docker 25 and later |
| `load` of a file with several platforms | Podman: an error. `podman pull oci-archive:FILE:TAG` can do it | Stores the one that this Ocre runs | |
| `load -t NAME` | It does not exist | The name for the image | |
| `save` in the format of OCI | Podman: only with `--format oci-archive` | Always | |
| The digest after `save` | Podman: another one, except with `--uncompressed` for an image that is not compressed. Docker: the same | Always the same. On a board, an image that was compressed cannot be saved | `compression=uncompressed` |

## Registries and signatures

| | Docker and Podman | Ocre | What to do |
|---|---|---|---|
| `login` | `-u`, `-p`, `--password-stdin` | `-u` and `--password-stdin`. There is no `-p`, because others can see it | |
| Where the login is saved | Podman: `$XDG_RUNTIME_DIR/containers/auth.json`. Docker: `~/.docker/config.json` | `auth.json` in the working directory, in the same format. On Linux, the two others are read too | |
| Programs for passwords, `credHelpers` | Yes | No | `ocre login` |
| Mirrors, http, and certificates of a registry | Podman: `registries.conf` and `certs.d`. Docker: `daemon.json` and `certs.d` | The file [`registries`](Images.md#certificates-mirrors-and-http), and `/etc/containers/certs.d` on Linux | |
| Registries for names without one | Podman: a list, `unqualified-search-registries`. Docker: always Docker Hub | None, or the only one with the option [`default`](Images.md#a-default-registry) | Write the full name, or choose one |
| Signatures | Podman: `policy.json`. Docker: with other programs | Of `cosign`, with [public keys](SignedImages.md#trust-a-key) in a directory | |
| Keys for the signatures | Podman: also ECDSA P-256, the type of `cosign generate-key-pair` | Only ECDSA P-384 and P-521 | [Create the key](SignedImages.md#create-a-key-pair) with `openssl`. `cosign` can use it too |
| Signatures with an account and the public log of Sigstore | Podman: yes | No, only with a key pair | `cosign sign --key` |
| Without any setting | Everything is accepted | The same | |
| The signature after `save` | Lost | Kept | |

## Run the same image in both

The image from [Building images](../containers/BuildingImages.md#convert-a-compiled-wasm-file) runs in both. This is with Podman 6.2, and the package `crun-wasm` of Fedora:

```sh
ocre load hello.tar
ocre run --rm hello:1.0

podman load -i hello.tar
podman run --rm --annotation run.oci.handler=wasm localhost/hello:1.0
```

- Podman gives a warning, because the platform is not the one of the computer.
- **Without the annotation, Podman tries to run the file as a program for Linux,** and fails with `Exec format error`. The list of Podman has only the older names, such as `wasi/wasm`. To add the new one, write this into `/etc/containers/containers.conf`. Then the annotation is not needed:

  ```toml
  [engine.platform_to_oci_runtime]
  "wasip1/wasm" = "crun-wasm"
  ```

- A container that needs a [virtual file](vfs/README.md), such as a timer, starts, but does not find it. Give it a usual file or directory in the same path with `-v`.
