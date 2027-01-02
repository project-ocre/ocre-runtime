<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Remote control

The `ocre` command on your computer can control the containers of another one. All the commands work, also with pipes, and `ocre attach`. It is for the [daemon](modes/daemon.md) on Linux, and for devices with [NuttX and Zephyr](#nuttx-and-zephyr). The computer with the command needs Linux, and [only the package `ocre-client`](Packages.md#only-the-command). The other one needs [only `ocre-server`](Packages.md#only-the-daemon) if it has Linux.

**Whoever can connect to the daemon has a shell on that system:** they can run any program as the user of the daemon, and use its files and its network. So only use the ways that are described here.

## Over SSH

If the other computer has an SSH server, this needs no configuration of Ocre, and has the users and the keys of SSH. First forward a port of your computer to the control socket. This runs until you press Ctrl-C:

```sh
ssh -N -L 127.0.0.1:7376:/run/ocre/ocre.sock USER@DEVICE
```

Then use it in another terminal:

```sh
ocre -H tcp://127.0.0.1:7376 ps
ocre -H tcp://127.0.0.1:7376 run --rm hello:1.0
```

- USER has to be a member of the group `ocre` on the other computer.
- While `ssh` runs, all the users of your computer can use the port.

## With a key

The daemon can also listen on a TCP port. The connection is encrypted, and only someone with a key can use it.

First create a key on your computer, for example with the name `my-laptop`. Each client should have its own one:

```sh
(umask 077; echo "my-laptop:$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')" > ocre.key)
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
- To remove a client, delete its line. This works at once, without a restart. Only a command that already runs goes on, such as `ocre logs -f`.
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

### NuttX and Zephyr

Our [firmware](../building/samples/firmware.md) has the remote control, unless you [leave it out](../building/samples/firmware.md#leave-out-a-feature). Your own one needs an option, for [NuttX](../building/application/NuttxConfiguration.md#remote-control) or for [Zephyr](../building/application/ZephyrConfiguration.md#remote-control), and a source of random numbers in the hardware.

Put the key into the flash of the device, in the file `/data/ocre.key` with NuttX, and `/lfs/ocre.key` with Zephyr. The device only listens if this file is there when it starts. Without it, nobody can connect, and the device shows `The remote control is off, because there is no file '...'`. This is how to create it:

- **NuttX:** type the line of the file `ocre.key` in the serial console:

  ```text
  nsh> echo "my-laptop:5f0c..." > /data/ocre.key
  ```

- **Zephyr:** its shell only writes bytes. Run this on your computer. It prints the commands for the serial console:

  ```sh
  echo "fs rm /lfs/ocre.key"
  od -An -v -tx1 ocre.key | sed 's|^ *|fs write /lfs/ocre.key |'
  ```

  The first command fails if there is no such file yet.

Then restart the device. It shows `The remote control listens on port 7376 of '0.0.0.0'`. Connect it to the network, and use its address:

```sh
ocre -H tcp://192.0.2.7:7376 -K ocre.key ps
```

- Use the serial console for the key, and not the network. The console and the history of your terminal then show it.
- The key is in the flash without encryption, so somebody who can open the device can read it. Use another key for each device.
- Everybody with a shell on the device can read and change the file.
- `CONFIG_OCRE_REMOTE_MAX_CLIENTS` commands can run at the same time, including the ones that wait for a container. The default is 2. The others wait until one of them has finished. A program that stays connected without a command does not keep the others out. The shell of the device always works.
- Each of them needs about 45 KB of memory for the encryption. Without enough memory, the device cannot check the key, and the client shows `The daemon at '...' has another key`, although the key is right. If this only happens with several commands at the same time, use a smaller number.
- Each command connects once, and the device needs some time to check the key.

## Without a key

This is only for tests, in a network where you trust everybody:

```sh
ocred -H /run/ocre/ocre.sock -H tcp://192.0.2.7:7376 --allow-tcp-without-key
ocre -H tcp://192.0.2.7:7376 --allow-tcp-without-key ps
```

A firmware needs `CONFIG_OCRE_REMOTE_WITHOUT_KEY`.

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

At most 64 clients can be connected to the daemon on Linux over TCP. The others wait, except if one of these does nothing at the moment. So somebody in the network without a key can keep the others out, but cannot do anything else. A firewall helps against this. The local socket always works.

## Images

The files of `ocre load` and `ocre save` are on your computer. The image goes through the connection, so the device needs no web server, and no space for the file itself:

```sh
ocre -H tcp://192.0.2.7:7376 -K ocre.key load hello.tar
ocre -H tcp://192.0.2.7:7376 -K ocre.key save -o copy.tar hello:1.0
```

With a URL, or with the name of an image in a registry, the device downloads it. So it must be able to reach the server, and `127.0.0.1` is the device itself:

```sh
ocre -H tcp://192.0.2.7:7376 -K ocre.key load http://192.0.2.10:8000/hello.tar
ocre -H tcp://192.0.2.7:7376 -K ocre.key pull ghcr.io/user/hello:1.0
```

A board cannot save an image whose layers [were compressed](Images.md#save-an-image).

## What is different

- The paths of `-v` and the devices of `-D` are the ones of the system of the daemon, and not the ones of your computer.
- `ocre pull` and `ocre load URL` download the image there. The files of `ocre load` and `ocre save` are [on your computer](#images).
- With NuttX and Zephyr, everything that is [different in the monolithic mode](modes/monolithic.md#differences-to-the-daemon) stays different. For example, only the last 4 KB of the output are in the logs. But the input is the one of the command on your computer, which can also be a file or a pipe.
- `ocre` reads its input before the container needs it. So in a script, the commands after `ocre run` could miss a part of their input. If the container does not need any, use `ocre run ... < /dev/null`.

## Different versions

The command and the daemon can be from different versions of Ocre. Only the version of the [control protocol](../how-it-works/ControlProtocol.md#version) has to be the same. If it is not, all the commands that use the daemon fail, and the message has both versions of the protocol:

```text
ocred speaks version 1 of the protocol, and the client speaks version 2
```

Then update the older side.

If the daemon is older and does not know something that you use, such as a new option, it refuses the command and tells what it does not know. Only a [capability](../containers/WritingContainers.md#capabilities) that it does not know is ignored, as always. `ocre version` shows the version of the command, and not the one of the daemon.

## If the connection is lost

After about 30 seconds without an answer, both sides give up. If a device with NuttX or Zephyr is sending something at that moment, it can need some minutes. Then this happens:

| Command | What happens |
|---------|--------------|
| `ocre run` and `ocre start` | The container is killed, as with Ctrl-C. A detached one continues |
| `ocre attach`, `ocre wait` and `ocre logs -f` | They end, and the container keeps running |
| `ocre pull`, and `ocre load URL` | The download is cancelled. NuttX and Zephyr finish it |
| `ocre load` with a file | Usually nothing is stored, but the device can already have a complete image. Check it with `ocre images` |
| `ocre save` | The file is not complete, and `ocre` removes it |

`ocre` tells that it has lost the connection, and fails.

To use a container for a long time over the network, start it with `-d`, and look at it with `ocre logs -f`.
