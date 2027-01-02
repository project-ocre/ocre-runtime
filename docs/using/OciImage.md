<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Ocre in Docker and Podman

This page is for anyone who wants to run Ocre itself in a container of Docker, Podman or another program that runs OCI containers. There is an OCI image for this, with Ocre ready to use.

**This page is not about the images that Ocre runs.** They are OCI images too, but the program in them is a WebAssembly file: check [Images](Images.md).

The image of this page is good to try Ocre, also on macOS and Windows, and to run it as a service on a computer that already has one of these programs. It is for x86-64 and 64-bit Arm, and has about 8 MB to download.

On a small device, [install a package](Packages.md) instead. Then nothing else is necessary.

This page uses the command `docker`. **Podman has the same commands, so replace `docker` with `podman`**, or install the package `podman-docker`, which does it for you.

This is the name of the image:

```text
ghcr.io/project-ocre/ocre-runtime/ocre
```

The tags are the version, such as `0.9.0`, and `latest`. Each [release](https://github.com/project-ocre/ocre-runtime/releases) has one. For the code of `main`, [build it](#build-the-image).

## Try it

Start Ocre:

```sh
docker run -d --name ocre ghcr.io/project-ocre/ocre-runtime/ocre
```

There are two kinds of containers here. This one is the OCI container, and it has the [`ocred` daemon](modes/daemon.md). The containers of Ocre run inside of it. They have their own images, and `docker exec ocre ocre` controls them:

```sh
docker exec ocre ocre ps
```

Write a first program, in the file `hello.c`:

```c
#include <stdio.h>

int main(void)
{
	printf("Hello from Ocre!\n");
	return 0;
}
```

Compile it, for example with the OCI image of the [WASI SDK](https://github.com/WebAssembly/wasi-sdk). Then make an image of it with [`ocre-image`](../containers/BuildingImages.md#with-ocre-image), which is a single file that you can download alone. Give the image to Ocre, and run it:

```sh
docker run --rm -v "$PWD:/work:z" -w /work ghcr.io/webassembly/wasi-sdk:wasi-sdk-29 \
    /opt/wasi-sdk/bin/clang -Os -o hello.wasm hello.c
ocre-image build -t hello:1.0 -o hello.tar hello.wasm
docker exec -i ocre ocre load < hello.tar
docker exec ocre ocre run hello:1.0
```

An image from a registry is downloaded by Ocre, and not by Docker. For a registry or a web server on your own computer, the address is `host.docker.internal` in Docker Desktop, and `host.containers.internal` in Podman.

To remove everything, also the containers of Ocre:

```sh
docker rm -f -v ocre
```

Next, check [all the commands](cli/ocre.md), and how to [write containers](../containers/WritingContainers.md).

## Commands

With an alias, the commands are the same as in the rest of the documentation:

```sh
alias ocre="docker exec -i ocre ocre"
ocre run -d -n web --restart always ghcr.io/user/web:1.0
ocre logs web
```

`docker logs ocre` only has the messages of the daemon. The output of each container is in `ocre logs`.

`ocre attach` needs a terminal: `docker exec -it ocre ocre attach web`. Press Ctrl-X and then D to leave it.

If you interrupt a `docker exec` without `-t`, the command continues inside. Use `ocre kill` to end a container that you started in this way.

## Use it from the host

On Linux, the `ocre` command of your computer can also control the daemon in the OCI container, through its [control socket](modes/daemon.md#the-control-socket). Then pipes, files and the terminal work as if Ocre was installed there. This does not work with Docker Desktop on macOS and Windows, because the socket cannot leave its virtual machine.

You need `ocre`: install [only the package `ocre-client`](Packages.md#only-the-command), or [build it](modes/daemon.md#build-it-from-the-source). Its version [can be different](RemoteControl.md#different-versions) from the one of the image.

Start Ocre with three directories of your computer: one for the socket, one for its state, and one for the files that the containers of Ocre can use:

```sh
mkdir -p ~/ocre/run ~/ocre/state ~/ocre/data
docker run -d --name ocre --user "$(id -u):$(id -g)" \
    -v ~/ocre/run:/run/ocre -v ~/ocre/state:/var/lib/ocre -v ~/ocre/data:"$HOME/ocre/data" \
    ghcr.io/project-ocre/ocre-runtime/ocre
```

Then tell `ocre` where the socket is, with `-H` or with the environment variable `OCRE_SOCKET`:

```sh
ocre -H ~/ocre/run/ocre.sock ps
```

- **The user must be the same.** `ocre` only trusts a daemon that runs as your own user, or as root. This is why there is `--user`, and why the state is in a directory of yours. With Podman without root, use `--userns keep-id:uid=1000,gid=1000` instead of `--user`.
- **With Docker without root,** use `--user 0:0`. There, root of the OCI container is your own user.
- **With SELinux,** as on Fedora, add `:z` to each `-v`, as in `-v ~/ocre/run:/run/ocre:z`. [Files](#files) has more about it.
- **Mount the directory of the socket,** and not the socket. The daemon creates a new one each time that it starts.
- **The paths are the ones in the OCI container.** With `ocre run -v /path:/data`, the daemon looks for `/path` there, and not on your computer. In the example, `~/ocre/data` has the same path on both sides, so it does not matter.
- **The daemon does the downloads.** So `ocre pull` uses the proxy and the certificates of the [OCI container](#network), and `localhost` is not your computer.

## Run it as a service

```sh
docker run -d --name ocre --restart unless-stopped --stop-timeout 20 -v ocre:/var/lib/ocre \
    ghcr.io/project-ocre/ocre-runtime/ocre
```

Or with Docker Compose:

```yaml
services:
  ocre:
    image: ghcr.io/project-ocre/ocre-runtime/ocre
    container_name: ocre
    restart: unless-stopped
    stop_grace_period: 20s
    volumes:
      - ocre:/var/lib/ocre

volumes:
  ocre:
```

There are two restart policies. The one of the OCI container starts Ocre with the computer. With Podman, this [needs more](#with-podman). Then Ocre starts its own containers, if they were created with [`--restart always` or `--restart unless-stopped`](cli/ocre.md#start-at-boot).

| What happens | Containers of Ocre |
|--------------|--------------------|
| `docker stop`, `docker restart` | They are asked to end. The next time, the ones with the policies `always` and `unless-stopped` start again |
| `docker kill`, or the computer loses its power | They end immediately. The next time, the same ones start |
| `docker rm`, and a new container with the same volume | The same, so this is how to [update](#update) |
| `docker rm`, without a volume | They are lost, together with the images |
| The daemon crashes | They end, and everything starts again because of the policy of the OCI container. Without an OCI container, they would keep running |

### With Podman

Podman has no daemon that starts the OCI container with the computer. A service of systemd does it. In older versions, such as 5.6, this service only starts the containers with the policy `always`. So use `--restart always` for the OCI container, and not `unless-stopped`. Then enable the service:

```sh
sudo systemctl enable podman-restart
```

If you use Podman without root, enable the one of your user, and let your services run while you are not logged in:

```sh
systemctl --user enable podman-restart
loginctl enable-linger
```

Or use a [Quadlet](https://docs.podman.io/en/latest/markdown/podman-systemd.unit.5.html) file.

### Time to stop

When the OCI container has to stop, the daemon sends `SIGTERM` to the containers of Ocre, so they can [finish their work](../containers/WritingContainers.md#stop). After 10 seconds, it kills the ones that are still running.

But Docker and Podman also have a limit for the whole container, and kill everything after it. The default is usually 10 seconds, but it can be shorter in Docker Desktop. So always set it to more than the 10 seconds of Ocre, as above. If they are first, nothing is damaged, but the containers have less time to save their data.

## Files

Everything is in `/var/lib/ocre`: [images, containers and volumes](../how-it-works/StateInformation.md). Keep it in a volume, as above. Only one Ocre can use it at the same time, and another one with the same volume does not start.

Ocre runs as the user `ocre` (1000), and not as root. If you use a directory of your computer and not a volume, it must belong to this user. Or run Ocre as the user that it belongs to:

```sh
docker run -d --name ocre --user "$(id -u):$(id -g)" -v "$PWD/state:/var/lib/ocre" \
    ghcr.io/project-ocre/ocre-runtime/ocre
```

Create the directory first, because Docker would create it for root. With Podman without root, use `--userns keep-id:uid=1000,gid=1000` instead of `--user`. If the system uses SELinux, as Fedora does, add `:z` to the directory: `-v "$PWD/state:/var/lib/ocre:z"`. The error for a wrong one is `Failed to use working directory '/var/lib/ocre': Permission denied`.

A container of Ocre can only get the directories and files that are inside of the OCI container. So to give it one of your computer, there are two steps:

```sh
docker run -d --name ocre -v /srv/data:/data ghcr.io/project-ocre/ocre-runtime/ocre
docker exec ocre ocre run -v /data:/mnt my-image
```

To write there, the user of Ocre needs the permission for it.

### Pins and other devices

A device of your computer also has to be inside of the OCI container first, and the user of Ocre has to be in its group. For the driver [`gpio`](vfs/drivers/gpio.md), with the device of a chip:

```sh
docker run -d --name ocre --device /dev/gpiochip0 --group-add "$(stat -c %g /dev/gpiochip0)" \
    ghcr.io/project-ocre/ocre-runtime/ocre
docker exec ocre ocre run -D /dev/led=gpio,port=gpiochip0,pin=17,out my-image
```

This only works if the group can use the device. If it belongs to root alone, check [how to change this](Packages.md#security-of-the-daemon).

## Network

The containers of Ocre use the network of the OCI container, if they have the `networking` [capability](../containers/WritingContainers.md#network), or a [virtual file](vfs/README.md#the-drivers) for the network. To reach one from outside, publish its port when you start Ocre:

```sh
docker run -d --name ocre -p 8080:8080 ghcr.io/project-ocre/ocre-runtime/ocre
docker exec ocre ocre run -d -n web -k networking ghcr.io/user/web:1.0
```

They share this network, so only one of them can use each port.

`ocre pull` accepts the servers with a certificate of a public authority. For your own authority, mount a file with its certificate, which replaces all the others: `-v /path/to/ca.pem:/etc/ssl/certs/ca-certificates.crt:ro`. For a proxy, set `-e https_proxy=http://proxy.example.com:3128`.

## An image with your programs

The OCI image has no images for Ocre in it. To add the one of your program, write it into a directory, in the form in which Ocre keeps it:

```sh
ocre-image build -t hello:1.0 --output-storage images hello.wasm
```

Then use this `Containerfile` or `Dockerfile`:

```dockerfile
FROM ghcr.io/project-ocre/ocre-runtime/ocre
COPY --chown=ocre:ocre images/ /var/lib/ocre/images/
```

They are only copied to the volume if it is new and empty.

## Health

The daemon answers after it has started the containers. To check this regularly, add these options, and `docker ps` shows if Ocre is healthy:

```sh
docker run -d --name ocre --health-cmd "ocre ps" --health-interval 30s --health-start-period 30s \
    ghcr.io/project-ocre/ocre-runtime/ocre
```

They are not in the image, because the format of OCI does not have them. This says nothing about the containers of Ocre: use `ocre ps` for them.

## Security

Whoever can use `docker exec` controls Ocre, and has the permissions of Ocre inside of the OCI container, but not more. Ocre needs no special permissions, so you can take away the default ones:

```sh
docker run -d --name ocre --read-only --tmpfs /run/ocre --cap-drop ALL --security-opt no-new-privileges \
    -v ocre:/var/lib/ocre ghcr.io/project-ocre/ocre-runtime/ocre
```

## Update

Download the new image, and start a new container with the same volume and options:

```sh
docker pull ghcr.io/project-ocre/ocre-runtime/ocre
docker stop ocre
docker rm ocre
```

Then use the command of [the service](#run-it-as-a-service) again.

## Build the image

This needs Docker or Podman, and the submodules of the repository:

```sh
git submodule update --init --recursive
packages/oci/build.sh ghcr.io/project-ocre/ocre-runtime/ocre
```

If you have both, it uses Docker. To choose Podman, set `CONTAINER_ENGINE=podman`.

For another processor, add for example `linux/arm64`. To test the image, check [Package tests](../contributing/tests/PackageTests.md#oci-image).

It is based on [Alpine Linux](https://alpinelinux.org), and only has the daemon and its command line. The [daemonless](modes/daemonless.md) program is not there, because an OCI container needs a program that is always running.
