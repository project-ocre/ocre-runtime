<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Remote control

The `ocre` command on your computer can control the containers of another one. All the commands work, also with pipes, and `ocre attach`. It is for the [daemon](modes/daemon.md) on Linux.

**Whoever can connect to the daemon has a shell on that system:** they can run any program as the user of the daemon, and use its files and its network. So only use the ways that are described here.

## Over SSH

If the other computer has an SSH server, this needs no configuration of Ocre, and has the users and the keys of SSH. First forward a port of your computer to the control socket. This runs until you press Ctrl-C:

```sh
ssh -N -L 127.0.0.1:7376:/run/ocre/ocre.sock USER@DEVICE
```

Then use it in another terminal:

```sh
ocre -H tcp://127.0.0.1:7376 ps
echo hello | ocre -H tcp://127.0.0.1:7376 run cat.wasm
```

- USER has to be a member of the group `ocre` on the other computer.
- While `ssh` runs, all the users of your computer can use the port.

## With a key

The daemon can also listen on a TCP port. The connection is encrypted, and only someone with a key can use it.

First create a key on your computer, for example with the name `my-laptop`. Each client should have its own one:

```sh
(umask 077; echo "my-laptop:$(openssl rand -hex 32)" > ocre.key)
```

Copy this file to the other computer in a safe way, for example with `scp`. Then start the daemon with it:

```sh
ocred -H /run/ocre/ocre.sock -H tcp://192.0.2.7:7376 -K ocre.key
```

Now use it from your computer:

```sh
ocre -H tcp://192.0.2.7:7376 -K ocre.key ps
```

Or only set this once:

```sh
export OCRE_SOCKET=tcp://192.0.2.7:7376 OCRE_KEY_FILE=~/ocre.key
ocre ps
```

### The key file

Each line is `NAME:KEY`. The name can have letters, digits, `.`, `_` and `-`. The key has 64 hexadecimal digits, and has to be random: never think of one yourself. Empty lines, and lines that begin with `#`, are ignored.

- The daemon can have several keys in its file. The one of a client has only one.
- The file has to belong to the user who runs the program, or to root, and nobody else may read it (`chmod 600`). Otherwise it is refused.
- To remove a client, delete its line. This works at once for new connections. The ones that are open stay open.
- Everybody in the network can see the name of the key, but not the key.
- Whoever gets the key later cannot decrypt what was recorded before.

### With the service of the package

Put the key where only the daemon can read it:

```sh
sudo install -D -o ocre -g ocre -m 600 ocre.key /etc/ocre/ocre.key
```

Then run `sudo systemctl edit ocred.service`, add this, and restart the service:

```ini
[Service]
ExecStart=
ExecStart=/usr/bin/ocred -G ocre -H /run/ocre/ocre.sock -H tcp://0.0.0.0:7376 -K /etc/ocre/ocre.key
```

The log has a line for each client that was refused, with its address: `journalctl -u ocred`.

## Without a key

This is only for tests, in a network where you trust everybody:

```sh
ocred -H /run/ocre/ocre.sock -H tcp://192.0.2.7:7376 --allow-tcp-without-key
ocre -H tcp://192.0.2.7:7376 --allow-tcp-without-key ps
```

There is no encryption and no password. **Everybody who can reach this port controls the daemon**, and everybody in between can read and change everything, also the environment variables of the containers.

## The address

| Address | Meaning |
|---------|---------|
| `tcp://192.0.2.7:7376` | For the daemon, only the network with this address. The client connects to it |
| `tcp://[2001:db8::7]:7376` | The same with IPv6 |
| `tcp://device.example:7376` | A name. The daemon uses the first address that it has |
| `tcp://0.0.0.0:7376` | For the daemon, all the networks with IPv4. `tcp://[::]:7376` is for all the ones with IPv6 |
| `tcp://192.0.2.7` | The port is 7376 |
| `tcp://192.0.2.7:0` | The daemon chooses a port that is free, and shows it when it starts |

At most 64 clients can be connected over TCP. The others wait. So somebody in the network without a key can keep the others out, but cannot do anything else. A firewall helps against this. The local socket always works.

## What is different

- The paths of `-v` and the devices of `-D` are the ones of the system of the daemon, and not the ones of your computer.
- `ocre pull` downloads the image there.
- `ocre` reads its input before the container needs it. So in a script, the commands after `ocre run` could miss a part of their input. If the container does not need any, use `ocre run ... < /dev/null`.

## If the connection is lost

After about 30 seconds without an answer, both sides give up:

| Command | What happens |
|---------|--------------|
| `ocre run` and `ocre start` | The container is killed, as with Ctrl-C. A detached one continues |
| `ocre attach`, `ocre wait` and `ocre logs -f` | They end, and the container keeps running |
| `ocre pull` | The download is cancelled |

`ocre` tells that it has lost the connection, and fails.

To use a container for a long time over the network, start it with `-d`, and look at it with `ocre logs -f`.
