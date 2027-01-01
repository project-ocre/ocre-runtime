<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Package tests

They install the [packages for Linux](../../using/Packages.md) in clean containers of Docker, and use them there as a user does. So they are end-to-end tests, as the [ones of the command line](EndToEndTests.md). This needs Docker and Python. First, build the packages:

```sh
packages/build.sh deb
tests/packages/test_packages.py deb
```

For Fedora, replace `deb` with `rpm`. By default, this uses all the distributions that the packages support, at the same time. Each line of the output begins with the name of its distribution. To use only one distribution, or only one of the tests:

```sh
tests/packages/test_packages.py deb --image debian:13 Daemonless
```

## What they test

| Test | Packages |
|------|----------|
| `Daemonless` | `ocre-daemonless` |
| `Daemon` | `ocre-server` and `ocre-client` on the same computer |
| `Remote` | `ocre-server` on one computer, and `ocre-client` on another one |
| `Keys` | `ocre-keys`, with daemonless and then with the daemon |

Each container has systemd, so the services are really used, and several users:

- The packages install with the libraries of the distribution, and the service starts.
- Each package has all its files and no others, and the licenses of everything that is in its [SBOM](../Sbom.md).
- The packages have all the [manual pages](../RenderDocs.md#manual-pages), `man` shows each one without a warning, and they refer to each other by name.
- The commands to install it are the ones of the [documentation](../../using/Packages.md#install).
- The daemon and its containers run as the user `ocre`. The permissions of its files and of the control socket are right.
- A member of the group can use all the commands. Another user cannot, and gets a message that tells how to join the group.
- A daemon that another user has started is not trusted.
- A mount that the user `ocre` cannot read is refused, but the service does not hide any directory.
- What the documentation says about ports and devices.
- With daemonless, each user has different containers, also root, and `sudo` never leaves files of root in the home of the user.
- When the system restarts, the right containers start. This is a restart of the Docker container, where systemd ends all the programs.
- The same if the power is lost, which is a `docker kill`.
- If the daemon crashes, the containers continue, and there is a new daemon.
- After an update, everything uses the new version.
- After a change between daemon and daemonless, the containers of the first one are not touched. They are still there after the way back.
- When the packages are removed, their services do not run anymore, and the data is still there.

With two computers:

- `ocre-client` controls the daemon of the other one with a [key](../../using/RemoteControl.md#with-a-key). It adds no user, group, service or directory to its own computer, and leaves nothing when it is removed.
- `ocre-server` works without any `ocre` command on its computer.
- `ocre-server` works next to `ocre-daemonless`, and each one has its own containers.
- `ocre-client` and `ocre-daemonless` replace each other, and cannot be installed together. The daemon does not notice it.
- `ocre-server` and `ocre-client` can be removed in any order.

With the keys:

- No other package needs, recommends or suggests `ocre-keys`. It only has public keys that Ocre accepts, and everybody can read them.
- With `--only-signed-images`, an image that only another key has signed is refused, until this key is next to the ones of the package.
- An update of the package removes a key that is not in it anymore. For the `.rpm`, the test only checks that the keys are not configuration files, which an update could keep. The own key of the user stays, also when the package is removed.

They do not test the start of a real computer. A `docker kill` also does not lose what was not written to the disk yet.

systemd needs the capability `SYS_ADMIN`, and to write to its own control groups. So do not run other programs in these containers that you do not trust.

## Other tools for OCI images

`tests/packages/test_compatibility.py` exchanges [images](../../using/Images.md) with the real tools: Podman with crun, Docker, containerd, skopeo, oras, wkg and cosign, and with two registries. It needs Docker with the [containerd image store](https://docs.docker.com/engine/storage/containerd/), and the packages for Fedora:

```sh
packages/build.sh rpm
tests/packages/test_compatibility.py
```

To only run some of the tests, add for example `Images` or `Signatures.test_cosign`.

- `Images`: Ocre pulls and loads what the others have built, copied or saved. The digest stays the same. It uses the logins that Podman and Docker have saved.
- `Signatures`: Ocre accepts what cosign has signed, also after a copy with oras, and refuses the image without the signature. cosign accepts an image after `ocre save`.
- `SavedImages`: the others read what `ocre save` writes, and Podman runs it.

The container with the tools comes from `ocre-sdk/tools/oci_tools.py`, with fixed versions. The Ocre SDK has the same tests for [`ocre-image`](../../using/cli/ocre-image.md).

## OCI image

`tests/packages/test_image.py` tests the [OCI image](../../using/OciImage.md). Build it first, with any name:

```sh
packages/oci/build.sh ocre:test
tests/packages/test_image.py ocre:test
```

Both use Docker, or Podman if there is no Docker. To choose one, set `CONTAINER_ENGINE`, for example `export CONTAINER_ENGINE=podman`.

To only run some of the tests, add for example `ImageTest.test_stop`.

It uses the image in the way that the documentation says:

- The version, the user, the labels, and that nothing is left of the processes that end.
- `docker stop`, with containers that end by themselves and with ones that do not, and also if Docker or Podman does not wait for them.
- Which containers start after `docker restart`, `docker kill`, and with a new OCI container on the same volume.
- A container that is a web server, on a port that is published.
- `ocre load` from a server with `https`, with a certificate that is trusted and with one that is not.
- Another user, a file system that is read-only, and an image that adds other files to this one.

It also needs `openssl`. The names of all the containers, volumes and images that it creates start with `ocre-img-test`, and it removes them at the end.

The [end-to-end tests of the command line](EndToEndTests.md#with-the-oci-image) also use the image.
