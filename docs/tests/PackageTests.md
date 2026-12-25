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
