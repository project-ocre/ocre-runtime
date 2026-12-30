<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Shell over the network

With SSH, you can use the shell of a device over the network, and so also the [`ocre`](cli/ocre.md) command. It is the same shell as in the serial console, and both can be used at the same time. This is for the [monolithic](modes/monolithic.md) mode. On Linux, use the SSH server of your system.

## NuttX

**Our [firmware](../building/samples/firmware.md) for the boards has an SSH server, `dropbear`.** There is no user in it, so nobody can log in until you create one. You can also build it [without SSH](../building/samples/firmware.md#without-ssh). In your own system, [enable it](../building/application/NuttxConfiguration.md#ssh) in the configuration.

First create a user in the serial console, once. The password needs at least 8 characters, with an uppercase letter, a lowercase letter, a digit and a special character:

```text
nsh> useradd USER PASSWORD
```

Then connect the device to the network, and start the server, after each restart:

```text
nsh> dropbear &
```

In your own system, it can also [start with the shell](../building/application/NuttxConfiguration.md#ssh).

Now use it from your computer. The port is 2222 by default:

```sh
ssh -p 2222 USER@ADDRESS
```

To copy a file to the device, use `scp` with the option `-O`. For example, this is an [image](Images.md#to-a-device), without a registry or a web server:

```sh
scp -O -P 2222 hello.tar USER@ADDRESS:/data/
```

Then load it on the device, and remove the file:

```text
nsh> ocre load /data/hello.tar
nsh> rm /data/hello.tar
```

- Only one user can be connected at a time.
- Only passwords are possible, and no public keys.
- The server creates its own key when it starts for the first time. **On the ESP32-S3, connect the Wi-Fi before that,** because the chip only has good random numbers while its radio is on. The key and the passwords are in [two files](../building/application/NuttxConfiguration.md#ssh) in the flash. The passwords are not readable there.
- If you have forgotten the password, remove the file with the passwords in the console, and create the user again.
- To stop the server, type `pkill -15 dropbear` in the console. You can start it again with `dropbear &`, except in the [simulator](../building/boards/nuttx/simulator.md#limitations).
- It has a [cost](../building/application/NuttxConfiguration.md#ssh): flash, and memory while the server runs.
- In the simulator, others can [predict the key](../building/application/NuttxConfiguration.md#ssh) of the server, because there are no good random numbers. Only use the server for tests there. QEMU has them, with a [device](../building/boards/nuttx/qemu.md#start).

### If the connection is lost with NuttX

This is different from Linux, because NuttX does not tell the command that its terminal is gone:

| Command | What happens |
|---------|--------------|
| `ocre attach` | It ends, and the container keeps running |
| `ocre run` and `ocre start` | A container that reads its input gets the end of it. Another one continues |
| `ocre logs -f` and `ocre wait` | They continue until the container ends |
| `ocre stop`, `ocre pull` and `ocre load` | They finish |

A command that continues still counts for [`CONFIG_OCRE_MAX_COMMANDS`](../building/application/NuttxConfiguration.md#the-ocre-command). To end one, log in again:

- `ocre kill` ends the container, and all the commands that wait for it.
- `pkill -15 ocre` ends all the `ocre` commands, as Ctrl-C does. So it also kills the containers of `ocre run`, but not the detached ones.

To use a container for a long time over the network, start it with `-d`.

## Zephyr

**Our [firmware](../building/samples/firmware.md) for Zephyr has an SSH server.** It is a part of Zephyr, where it is still marked as experimental. Nobody can log in until you start it. You can also build the firmware [without SSH](../building/samples/firmware.md#shells-of-zephyr).

First create the key of the server in the serial console, once, and save it in the flash. The time is random. In our tests, it was 1 minute on the Pico Plus 2 W, and between 2 and 5 minutes on the ESP32-S3:

```text
ocre:~$ net ssh_key gen 0 rsa 2048
ocre:~$ net ssh_key save 0 priv server
```

Then connect the device to the network, load the key, and start the server with a user and a password, after each restart:

```text
ocre:~$ net ssh_key load 0 priv server
ocre:~$ net sshd start -u USER -p PASSWORD
```

Now use it from your computer. The port is 22 by default:

```sh
ssh USER@ADDRESS
```

- **Always give a password.** It has at most 31 characters, and the device does not save it. Everybody who can use the console can start the server with another one.
- Only one user can be connected at a time. If a connection was lost, it can [still have this place](#if-nobody-can-log-in-with-zephyr).
- The key of the server must be an RSA key.
- **Do not log in while the device downloads something with https,** such as with `ocre pull`. One of the two [could fail](../building/application/ZephyrConfiguration.md#ssh).
- **On the ESP32-S3, connect the Wi-Fi before you create the key,** because the chip only has good random numbers while its radio is on.
- It has a [cost](../building/application/ZephyrConfiguration.md#ssh): flash and memory, also if nobody starts it.
- The key is in the flash, and it is not encrypted there.
- It is not possible to copy files with `scp`. Use [`ocre pull`](cli/ocre.md#ocre-image-pull), or `ocre load` with the URL of a [web server](Images.md#to-a-device).
- To stop the server, type `net sshd stop` in the console.
- In the simulator and in QEMU, others can predict the key of the server, because there are no good random numbers. Only use the server for tests there.

### If the connection is lost with Zephyr

When the server notices it, the command that is running ends, because the shell can only accept the next user after it:

| Command | What happens |
|---------|--------------|
| `ocre attach` | It ends, and the container keeps running |
| `ocre run` and `ocre start` | The container is killed, as with Ctrl-C. A detached one continues |
| `ocre logs -f` and `ocre wait` | They end, and the container keeps running |
| `ocre stop`, `ocre pull` and `ocre load` | They finish |

To use a container for a long time over the network, start it with `-d`.

If your computer does not take the output anymore, for example because `ssh` is suspended, the device waits for 5 seconds. Then it throws the output away. If your computer still takes nothing after about 10 seconds, the server usually ends the connection, and the same happens as in this table: a container that is not detached is killed. `ocre logs` only has the end of the output, [4 KB by default](../building/application/ZephyrConfiguration.md#logs-of-the-containers).

### If nobody can log in with Zephyr

The server only has place for one connection, and closes all the others at once. It has no time limit for a connection that does nothing:

- **A computer that disappears,** for example because it lost its Wi-Fi, does not tell it to the server. If the command that is running writes nothing, such as `ocre wait`, the server only notices it when it changes the keys of the connection. This can take about one hour. Until then, the command continues.
- **Somebody who connects and does not log in** keeps the place for as long as they want. So only start the server in a network that you trust.

To end the connection, type this in the serial console:

```text
ocre:~$ net sshd kill -t 0
```
