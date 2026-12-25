<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Package tests

They install the [packages for Linux](../Packages.md) in clean containers of Docker, and use them there. This needs Docker and Python. First, build the packages:

```sh
packages/build.sh deb
tests/packages/test_packages.py deb
```

For Fedora, replace `deb` with `rpm`. By default, this uses all the distributions that the packages support. To use only one distribution, or only one of the two packages:

```sh
tests/packages/test_packages.py deb --image debian:12 Daemonless
```

## What they test

Each container has systemd, so the services are really used:

- The package installs with the libraries of the distribution, and the service starts.
- Only root can use the containers and the control socket.
- When the system restarts, the right containers start. This is a restart of the Docker container, where systemd ends all the programs.
- The same if the power is lost, which is a `docker kill`.
- If the daemon crashes, the containers continue, and there is a new daemon.
- After an update, everything uses the new version.
- The other package replaces the first one, and finds its containers.
- When the package is removed, nothing runs anymore, and the data is still there.

They do not test the start of a real computer. A `docker kill` also does not lose what was not written to the disk yet.

systemd needs the capability `SYS_ADMIN`, and to write to its own control groups. So do not run other programs in these containers that you do not trust.

## OCI image

`tests/packages/test_image.py` tests the [OCI image](../OciImage.md). Build it first, with any name:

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
- `ocre pull` with `https`, with a certificate that is trusted and with one that is not.
- Another user, a file system that is read-only, and an image that adds other files to this one.
- The common test of the [command line](SystemTests.md#command-line), inside of the image. This is the only one that uses the C library of Alpine Linux, which is musl.

It also needs `openssl`. The names of all the containers, volumes and images that it creates start with `ocre-img-test`, and it removes them at the end.
