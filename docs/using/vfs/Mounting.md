<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Mounting

This page has the rules that are the same for all the [drivers](README.md#the-drivers): how to write the option `-D`, what the container sees, and what the errors mean.

## The option

The option `-D` of `ocre run` and `ocre create` adds one virtual file. Use it again for each one:

```
-D PATH=DRIVER[,OPTION[=VALUE]]...
```

For example, in `-D /etc/app.conf=bind,src=/home/user/app.conf,ro`:

| Part | Here | Rules |
|------|------|-------|
| Path in the container | `/etc/app.conf` | It is absolute. The directories that lead to it do not need to exist. `.`, `..` and repeated `/` are removed |
| Driver | `bind` | One of the [list](README.md#the-drivers), or one that [your application adds](../../building/application/WritingDrivers.md#register-it) |
| Options | `src=...` and `ro` | In any order, each one only once. The page of each driver has them. Some have no value |

A number is decimal, or hexadecimal if it starts with `0x`. The [times of a timer](drivers/timer.md#options) have their own form.

### Special characters

`=` and `,` separate the parts. To use one of them in a path, a name or a value, write a `\` before it. To write a `\`, use two.

The shell also gives a meaning to `\`, to spaces and to some other characters. So put the whole text between single quotes. <!-- only: website -->This is the same in the shells of Linux, NuttX and Zephyr. <!-- end -->Here the file of the host is `/tmp/a,b.txt`:

<!-- run: linux -->

```sh
echo hello > '/tmp/a,b.txt'
ocre run --rm -D '/note=bind,src=/tmp/a\,b.txt' show:1.0 /note
```

```
hello
```

This is `show.c`. The next pages also use it:

<!-- file: show.c -->

```c
#include <stdio.h>

int main(int argc, char *argv[])
{
	for (int i = 1; i < argc; i++) {
		FILE *file = fopen(argv[i], "r");
		int c;

		if (!file) {
			perror(argv[i]);
			return 1;
		}

		while ((c = fgetc(file)) != EOF) {
			putchar(c);
		}

		fclose(file);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o show.wasm show.c
ocre-image build -t show:1.0 -o show.tar show.wasm
```

Then load `show.tar`, as in the [first example](README.md#the-first-example).

<!-- only: nuttx, zephyr -->

In a firmware, the length of a command is limited. With many virtual files, increase these options:

| System | Characters | Words |
|--------|------------|-------|
| NuttX | `CONFIG_LINE_MAX`, 80 by default, and 512 in our firmware | `CONFIG_NSH_MAXARGUMENTS`, 7 by default, and 32 in our firmware |
| Zephyr | `CONFIG_SHELL_CMD_BUFF_SIZE`, 256 by default | `CONFIG_SHELL_ARGC_MAX`, 20 by default |

<!-- end -->

## Several virtual files

- If a path is inside of another one, the longest one is used. For example, with `/data=bind,src=/srv` and `/data/null=null`, the driver `null` serves `/data/null`, and `bind` serves everything else in `/data`.
- The same path cannot be used twice, also not by a virtual file and a mount. The container is not created.
- The same file of the host or server can be used in more than one path, and in more than one container. The page of each driver says what this means. A [pin](drivers/gpio.md) or a [register](drivers/mmio.md) can only be in one path of one container.

## What hides what

A virtual file hides what the container has in the same path, from a mount or from its own root directory:

- The container only sees the virtual file, also when it lists the directory.
- What it writes does not reach the hidden file.
- The hidden file does not change, and is still there for the others.

The directories that lead to a virtual file also exist for the container, even if it has no files at all. Then nothing else can be created in them: this fails with `EROFS`, or with `ENOENT` if the container has a root directory of its own, but they do not exist there. If they also exist in a mount or in its root directory, it sees both contents together.

Nobody can mount something on `/`, except a directory with the driver [`bind`](drivers/bind.md).

## What the container can do

What `open()`, `read()`, `write()` and `poll()` do depends on the driver. This is the same for all of them:

| Function | What happens |
|----------|--------------|
| `open()` with `O_CREAT` | The file exists already, so this has no effect. With `O_EXCL`, it fails with `EEXIST` |
| `open()` with `O_DIRECTORY`, or of something below the file | Fails with `ENOTDIR` |
| A path of more than 4096 bytes, in any function | Fails with `ENAMETOOLONG`. A relative path counts together with its directory. This is for all the paths of a container that has a virtual file, also the ones of its usual files |
| `open()` or `accept()` with too many files | Fails with `EMFILE`, and the driver does not notice it. So a client that waits for `accept()` is not lost. A thread that waits in one of them already counts. The maximum for each container is 256 on Linux<!-- only: nuttx, zephyr -->, and `CONFIG_OCRE_VFS_MAX_FILES` on NuttX and Zephyr, which is 16 by default<!-- end -->. A directory of `bind` and what is in it do not count, because the runtime engine serves them |
| `read()`, `write()` with a size of 0 | Return 0. The driver does not notice it |
| `readv()`, `writev()` | Like one `read()` or `write()` with all the buffers together, of up to 64 KB and 64 bytes. A [datagram](drivers/net.md#udp-talk-to-one-address) that is larger is not sent, and the error is `EMSGSIZE` |
| `read()` of a file open only for writing, and the opposite | Fails with `EBADF` |
| `pread()`, `pwrite()`, `lseek()` | Only for regular files. For devices and connections, they fail with `ESPIPE` |
| `recv()`, `send()`, `accept()`, `shutdown()` | Only for connections. For the other files, they fail with `ENOTSOCK`. The flags of `recv()` are not supported: with one of them, it fails with `ENOTSUP` |
| The other functions for sockets, such as `setsockopt()`, `getpeername()` and `recvfrom()` | They are in the library for sockets of the runtime engine, which does not know the virtual files: they fail with `EBADF`. The driver [`net`](drivers/net.md#sockets-the-own-and-the-other-address) has files for the addresses and for UDP |
| `poll()` | Works with virtual files, usual files, sockets and a time limit together |
| `fcntl()` with `F_SETFL` | Changes `O_NONBLOCK` and `O_APPEND`. The exception is a file of `bind` that was opened with `O_APPEND`: it cannot be removed, and each write still goes to the end of the file |
| `fstat()`, `stat()` | Give the type of the file, and its size if it is a regular file. For a socket of [`net`](drivers/net.md#sockets-the-own-and-the-other-address), `fstat()` also gives its number in `st_ino`. The times are 0, except for `bind`. With [`timerfd`](drivers/timerfd.md#get-the-time-that-is-left), `fstat()` gives the state of the timer instead |
| `isatty()` | Always 0 |
| `ftruncate()` | Fails with `EINVAL`, except for `bind` |
| `fsync()`, `fdatasync()` | Save a file of [`bind`](drivers/bind.md#a-file). For the other drivers, they do nothing, and succeed |
| `unlink()`, `rmdir()`, `rename()` | Fail with `EBUSY`. This is also for the directories that lead to a virtual file |
| `mkdir()`, `symlink()`, and `link()` to this path | Fail with `EEXIST` |
| `link()` from this path | Fails with `EXDEV` |
| `readlink()` | Fails with `EINVAL` |
| `utimensat()`, `futimens()` | Fail with `EPERM` |
| `posix_fallocate()` | Fails with `ENOTSUP` |
| `ioctl()` | Does not reach the driver |

A function that waits can always be interrupted:

- `ocre kill` ends the container immediately.
- With `ocre stop`, the [handler](../../containers/WritingContainers.md#stop) runs, and the function then fails with `EINTR`.
- If another thread closes the file, the function fails with `EBADF`.

A directory that is mounted with `bind` is served by the runtime engine, and not by a driver. So all of this is only for the directory itself, and not for the files in it.

A symbolic link to a virtual file does not work.

The file descriptors of virtual files are large numbers, from 1048576. `poll()` and `select()` work with them, and most programs do not notice this. But do not use one as the index of an array, and do not compare it with `FD_SETSIZE`. A library that does this, as some do before `select()`, refuses the file. Use `poll()` then.

## Errors

If something is wrong, the container is not created, and the command says why. For example:

```text
Failed to create container: There is no driver 'timr'
```

| Reason | What is wrong |
|--------|---------------|
| `Invalid device format: '...': must be PATH=DRIVER[,OPTION[=VALUE]]...` | There is no `=`, or no driver after it |
| `Invalid device format: '...': path must be absolute` | The path does not start with `/` |
| `There is no driver '...'` | The name is wrong<!-- only: nuttx, zephyr -->, or the option of the driver is not enabled on NuttX or Zephyr<!-- end --> |
| `The driver '...' does not have the option '...'` | |
| `The option '...' was given twice` | |
| `Invalid value for the option '...': '...'` | It is not one of the values that are possible. A number can also be too small or too large |
| `The image needs '...' in '...', and ...` | The driver, or its options, are not what the program expects. [This list](../Images.md#if-the-driver-does-not-fit) explains it |
| `Something else is mounted on '...'` | Two virtual files or mounts have the same path, or there is a `bind` on `/` and the capability `filesystem` |
| `There are two devices in '/net'` | The capability `networking` uses [`/net`](drivers/net.md#the-files), and a virtual file or a mount has the same path |
| `The path of '...' is outside of the root directory` | It has too many `..` |
| `Cannot use '...': ...` | The source of a `bind` or of a mount, for example because it does not exist |
| `The user '...' cannot read '...'` | On Linux, the program that creates the container does not have the permission. With the daemon, this is the user of the daemon |
| `Only a directory can be mounted on '/'` | |
| `The path of a directory cannot have ':': '...'` | Only for a directory with [`bind`](drivers/bind.md) |
| `A container already has ...` | Each [pin](drivers/gpio.md#one-container-for-each-pin) and each [register](drivers/mmio.md#one-container-for-each-register) belongs to only one container, until it is removed |
| `Cannot use '/dev/...': Permission denied` | On Linux, the user of Ocre cannot use the [chip](drivers/gpio.md#names-and-ports-on-linux) or the [registers](drivers/mmio.md#where-the-registers-come-from-on-linux) |
| `Pin ... of '...' is in use by '...'` | On Linux, the kernel or another program already has this [pin](drivers/gpio.md#names-and-ports-on-linux) |
| `This system has no random numbers that are good enough for keys. ...` | Check the [driver `random`](drivers/random.md#errors) <!-- only: nuttx, zephyr --> |
| `Cannot mount '...': ...` | The driver did not tell more than this |
| `Failed to initialize the virtual files: ...` | On Zephyr, one of the [limits](../../building/application/ZephyrConfiguration.md#limits) is too small <!-- only: nuttx, zephyr --> |
| `'...' needs the virtual files, which are not enabled. ...` | On Zephyr or NuttX, the firmware was built without `CONFIG_OCRE_VFS` <!-- only: nuttx, zephyr --> |

The other ones are from the driver, and say which options it needs.

If the file does not work later, for example because a server does not answer, the container starts, and its functions fail. The page of each driver has the errors.

## What is kept

The virtual files are a part of the container, like its other options. They are there again each time that it starts, also after a restart of the system. To change them, remove the container and create it again.

Each time that the container starts, its files are open for the first time. For example, a timer starts again from the beginning. What a driver keeps is only lost when the container is removed, or when the process of Ocre ends.

## Files that nobody has asked for

If an image needs one of the protocols `null`, `random`, `timer` and `timerfd`, and there is no `-D` for its path, Ocre adds the driver by itself. These files reach nothing outside of the container. [Automatic mounts](../../containers/ImageFormat.md#automatic-mounts) has the rules, and [`--no-need`](../Images.md#switch-off-a-need) prevents it.

## Security

- The container cannot do more than what the options say, also if its program is malicious. It cannot change the options, and it cannot use another driver.
- Whoever can create containers can use all the drivers. With `bind` and `-v`, this is every file that the user of Ocre can use. With [`mmio`](drivers/mmio.md#security), who can use the registers of a device can control the whole system.
- Ocre does not prevent that two containers use the same thing, for example the same file. But each [pin](drivers/gpio.md#one-container-for-each-pin) and each [register](drivers/mmio.md#one-container-for-each-register) belongs to only one container, until it is removed.
- **Do not use a virtual file to hide a secret** that is in a mounted directory. A symbolic link in that directory leads to the file below, also a link that was already there, and also if the directory is read-only. Mount another directory instead.
- **`ro` only protects what the container cannot reach in another way.** Do not mount anything with write access that contains, or is a part of, what has to stay as it is:

| Options | What the container can do | Warning |
|---|---|---|
| `-v /srv:/srv -v /srv/conf:/srv/conf:ro` | Create a link in `/srv` that leads to `conf`, and change the files through it | `The container can change '/srv/conf', because it is also inside of '/srv', which is not read-only` |
| `-v /srv:/srv:ro -v /srv/conf:/conf` | Change the files that it sees in `/srv/conf`, because they are also in `/conf` | The same kind of warning |
| `-v /srv:/srv:ro -v /srv/conf:/srv/conf` | Change the files in `/srv/conf` | None, because the options say it clearly |

Ocre only compares the paths, after it has followed the symbolic links. So there is no warning if a file has a second name (a hard link), or if the host has mounted the same directory at two places.
