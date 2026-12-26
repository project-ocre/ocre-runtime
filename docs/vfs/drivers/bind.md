<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Driver bind

A file, a directory or a device of the host, in a path of the container. Use it to give a container a configuration file, a directory with data, or a serial port.

The option [`-v`](../../WritingContainers.md#files) and the capability `filesystem` are short forms of it, and usually easier to write:

| | `-v` | `bind` |
|---|---|---|
| A directory, a file, or a device of Linux | `-v /srv/data:/data` | `-D /data=bind,src=/srv/data` |
| Read-only | `-v /srv/data:/data:ro` | `-D /data=bind,src=/srv/data,ro` |
| On `/` | No | Yes, a directory |
| A path of the host with `:` | No | Yes |
| A [volume](../../cli/commands.md#volume-management) | `-v my-data:/data` | No |

It works on Linux, Zephyr and NuttX. On the last two, it needs `CONFIG_OCRE_VFS_BIND`, which is enabled by default if there are virtual files and `CONFIG_OCRE_FILESYSTEM`. Only a container [without other virtual files](#only-directories) can have directories without this. The container does not need the capability `filesystem`.

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

## Options

```
-D PATH=bind,src=HOST_PATH[,ro]
```

| Option          | What it does |
|-----------------|--------------|
| `src=HOST_PATH` | Absolute path in the host. Needed. It must exist when the container is created, and for the [programs of Linux](#linux) also when it starts |
| `ro`            | The container cannot change anything |

On Linux, the path is seen by the program that runs the containers. For the daemon, this is `ocred`, with its user and its permissions.

## A file

| Function | What it does |
|----------|--------------|
| `open()` | Opens the file of the host. With `O_TRUNC`, it is emptied first |
| `read()`, `write()`, `pread()`, `pwrite()`, `lseek()` | As usual. They do not wait for anything else than the disk |
| `write()` with `O_APPEND` | Writes at the end |
| `poll()` | It can always be read and written |
| `stat()`, `fstat()` | A regular file, with its size and the time of the last change. On Zephyr, the time is 0 |
| `ftruncate()` | Changes the size, if it is open for writing. Otherwise, it fails with `EINVAL` |
| `fsync()`, `fdatasync()` | Save the file, as `fsync()` of the host does. On Zephyr and NuttX, some file systems only write the data to the storage then, or when the file is closed |
| `unlink()`, `rename()` | Fail with `EBUSY`. The container can change the content, but not remove the file |

The file is looked up each time that it is opened. If the host replaces it with another one, the container sees the new one when it opens it again. If the host removes it, `open()` fails with `ENOENT`, also with `O_CREAT`.

On Linux, [symbolic links](#symbolic-links) in `src` are only followed when the container is created.

Two containers can use the same file. There are no locks: they have to agree about who writes what.

## A directory

The runtime engine serves it, in the same way as for `-v`. The container can do everything that is possible with [its files](../../WritingContainers.md#files), and it cannot leave the directory. With `ro`, everything that would change something fails with `EROFS`.

- The path in the container cannot have `:`.
- It can be mounted on `/`, but not together with the capability `filesystem`, which does the same.
- If it does not exist anymore when the container starts, the container ends with the exit code 127. With the [programs of Linux](#linux), it does not start, except if there are [only directories](#only-directories).

### Only directories

If everything that a container has are directories without `ro`, from `bind`, `-v` or `filesystem`, then the runtime engine serves them alone. This is a little faster, and on Zephyr and NuttX it does not need `CONFIG_OCRE_VFS`. There are some differences:

- The directories that lead to a mounted one do not exist for the container. For example, with only `/srv/data`, it cannot list `/` or `/srv`. It also does not see `data` in the list of a directory that is mounted on `/srv`, but it can open `/srv/data`.
- On Linux and NuttX, a [symbolic link](#symbolic-links) in `src` is followed again each time that the container starts.
- If the source does not exist when the container starts, it always ends with the exit code 127. So a [restart policy](../../cli/commands.md#container-create) tries it again, for example until a USB stick is there.

## Devices of Linux

A character device works too, such as a serial port:

| Function | What it does |
|----------|--------------|
| `read()`, `write()` | Wait until the device is ready. With `O_NONBLOCK`, they fail with `EAGAIN` |
| `poll()` | Waits for the device |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device |
| `ftruncate()` | Fails with `EINVAL` |

`ioctl()` and the functions of `termios.h` do not reach the device. Configure it in the host, for example with `stty -F /dev/ttyUSB0 115200 raw -echo`.

## Errors

| Function | Error | Reason |
|----------|-------|--------|
| `open()` for writing, or with `O_TRUNC` | `EROFS` | The option `ro` |
| `open()` | `EACCES` | The user of Ocre is not allowed to use the file |
| `open()` | `ENOENT` | The host has removed the file |
| `open()` | `EISDIR` | The host has replaced the file by a directory |
| `open()` | `ELOOP`, `ENOTDIR` | The file, or a directory of its path, was replaced by a [symbolic link](#symbolic-links) |
| `write()`, `pwrite()` | `ENOSPC` | There is no space |
| `lseek()` | `EINVAL` | The position would be negative |

If `src` is something else, such as a socket or a pipe, the container is not created.

## Examples

### A configuration file

The container can read its configuration, but not change it. The program is [`show.c`](../Mounting.md#special-characters).

On Linux and NuttX:

<!-- run: linux, nuttx -->

```sh
echo 'name = kitchen' > /tmp/app.conf
ocre run --rm -D /etc/app.conf=bind,src=/tmp/app.conf,ro show.wasm /etc/app.conf
```

```
name = kitchen
```

In the Zephyr shell, `fs write` writes bytes, as hexadecimal numbers. These are `hello` and the end of the line:

<!-- run: firmware -->

```sh
fs write /lfs/app.conf 68 65 6c 6c 6f 0a
ocre run --rm -D /etc/app.conf=bind,src=/lfs/app.conf,ro show.wasm /etc/app.conf
```

```
hello
```

### A directory that is read-only

This program tries to change something. Save it as `change.c`:

<!-- file: change.c -->

```c
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void result(const char *what, int rc)
{
	printf("%s: %s\n", what, rc < 0 ? strerror(errno) : "it worked");
}

int main(void)
{
	result("create a file", open("/data/new.txt", O_WRONLY | O_CREAT, 0644));
	result("create a directory", mkdir("/data/new", 0755));
	result("list the directory", open("/data", O_RDONLY | O_DIRECTORY));

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o change.wasm change.c
```

<!-- run: linux, nuttx -->

```sh
mkdir -p /tmp/shared
ocre run --rm -D /data=bind,src=/tmp/shared,ro change.wasm
```

```
create a file: Read-only file system
create a directory: Read-only file system
list the directory: it worked
```

It is the same on Zephyr, with a directory such as `/lfs/shared`. The command `fs mkdir` creates it.

### A serial port

This program sends a line to a device, and prints the answer. It waits at most 2 seconds for it. Save it as `ask.c`:

<!-- file: ask.c -->

```c
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	char answer[64];
	size_t size = 0;
	int fd = open("/dev/device", O_RDWR);

	if (fd < 0 || write(fd, "version\n", 8) != 8) {
		perror("/dev/device");
		return 1;
	}

	struct pollfd file = {.fd = fd, .events = POLLIN};

	/* The answer can arrive in several parts, and ends with the end of the line */

	while (size < sizeof(answer) && poll(&file, 1, 2000) > 0) {
		ssize_t part = read(fd, answer + size, sizeof(answer) - size);

		if (part <= 0) {
			break;
		}

		size += part;

		if (answer[size - 1] == '\n') {
			printf("The device answered: %.*s", (int)size, answer);
			return 0;
		}
	}

	printf("There is no answer\n");

	return 1;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o ask.wasm ask.c
```

With a device that answers `1.2`:

<!-- run: serial -->

```sh
stty -F /dev/ttyUSB0 115200 raw -echo
ocre run --rm -D /dev/device=bind,src=/dev/ttyUSB0 ask.wasm
```

```
The device answered: 1.2
```

## Linux

The [daemon](../../programs/daemon.md) and [daemonless](../../programs/daemonless.md) programs look for `src` again each time that the container starts. If it does not exist, the container does not start, or [ends immediately](#only-directories).

### Symbolic links

If `src` is a symbolic link, or if there is one in its path, the container gets what it leads to. The links are followed when the container is created. With the daemon and daemonless programs, this happens again each time that it starts.

After that, they are not followed anymore: if a part of the path of a file is replaced by a link later, the container cannot open the file. If the link was already there, and the host changes where it leads to, the container still gets the old file.

**`src` should not be inside of a directory that a container can write.** This container could put a symbolic link in its place. It is not followed while the container runs, but the next time that the container is created or started.

## Zephyr

The paths are the ones of the Zephyr file system, such as `/lfs/app.conf`. There are no devices like the ones of Linux.

How many files can be open is [limited](../../ZephyrConfiguration.md#limits) for all the containers together. When there are too many, `open()` fails.

## NuttX

The paths are the ones of NuttX, such as `/data/app.conf`. [Symbolic links](#symbolic-links) are handled as on Linux. A serial port was not tested.

### GPIO

For a pin, the driver [`gpio`](gpio.md) is usually better: it also waits for a change of the pin, and the same image works on Zephyr. With `bind`, the container gets the device of NuttX as it is.

With `CONFIG_DEV_GPIO=y`, and if the board supports it, NuttX has a device for each pin, such as `/dev/gpio2`. `ls /dev` shows them. NuttX decides which pins are for input or output, and the container cannot change this.

| Function | What it does |
|----------|--------------|
| `read()` | Returns `0` or `1` as text, without an end of the line. After that, it returns 0 bytes until the device is opened again |
| `write()` | Changes the pin to `0` or `1`. It writes only one byte, and ignores the others. Something else fails with `EINVAL`, and a pin for input with `EACCES` |
| `poll()` | Does not see that a pin changes. NuttX only reports this if another of its programs has enabled the interrupt of the pin |

This program turns on an output for one second. Save it as `pulse.c`:

<!-- file: pulse.c -->

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
	int fd = open("/dev/output", O_WRONLY);

	if (fd < 0 || write(fd, "1", 1) != 1) {
		perror("/dev/output");
		return 1;
	}

	sleep(1);
	write(fd, "0", 1);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o pulse.wasm pulse.c
```

<!-- not run: it needs a board with GPIO -->

```sh
ocre run --rm -D /dev/output=bind,src=/dev/gpio2 pulse.wasm
```

For `poll()`, set `CONFIG_DEV_GPIO_NPOLLWAITERS` to 2 or more. Ocre itself needs one of them. With the default of 1, `poll()` returns immediately with `POLLHUP`.
