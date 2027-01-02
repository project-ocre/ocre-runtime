<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# bind

A file, a directory or a device of the host, in a path of the container. Use it to give a container a configuration file, a directory with data, or a serial port.

The option [`-v`](../../../containers/WritingContainers.md#files) and the capability `filesystem` are short forms of it, and usually easier to write:

| | `-v` | `bind` |
|---|---|---|
| A directory, a file, or a device<!-- only: website --> of Linux or NuttX<!-- end --> | `-v /srv/data:/data` | `-D /data=bind,src=/srv/data` |
| Read-only | `-v /srv/data:/data:ro` | `-D /data=bind,src=/srv/data,ro` |
| On `/` | No | Yes, a directory |
| A path of the host with `:` | No | Yes |
| A [volume](../../cli/ocre.md#volumes) | `-v my-data:/data` | No |

The container does not need the capability `filesystem`.

It works on Linux, NuttX and Zephyr, with some [differences](#differences-between-the-systems): for example, Zephyr has no devices. <!-- only: nuttx, zephyr -->

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this driver is [`file`](../protocols/file.md), [`directory`](../protocols/directory.md) or [`device`](../protocols/device.md), depending on the source. It can also take the place of another one, for example for a test. Then there is a warning, because Ocre cannot check what is in the source.

## Options

```
-D PATH=bind,src=HOST_PATH[,ro]
```

| Option          | What it does |
|-----------------|--------------|
| `src=HOST_PATH` | Absolute path in the host. Needed. It must exist when the container is created, and with the programs of Linux also [when it starts](#differences-between-the-systems) |
| `ro`            | The container cannot change anything |

On Linux, the path is seen by the program that runs the containers. For the daemon, this is `ocred`, with its user and its permissions.

## A file

| Function | What it does |
|----------|--------------|
| `open()` | Opens the file of the host. With `O_TRUNC`, it is emptied first |
| `read()`, `write()`, `pread()`, `pwrite()`, `lseek()` | As usual. They do not wait for anything else than the disk |
| `write()` with `O_APPEND` | Writes at the end |
| `poll()` | It can always be read and written |
| `stat()`, `fstat()` | A regular file, with its size and the time of the last change.<!-- only: nuttx, zephyr --> Both can be [different](#differences-between-the-systems) on NuttX and Zephyr<!-- end --> |
| `ftruncate()` | Changes the size, if it is open for writing. Otherwise, it fails with `EINVAL` |
| `fsync()`, `fdatasync()` | Save the file, as `fsync()` of the host does.<!-- only: nuttx, zephyr --> On NuttX and Zephyr, this is [more important](#differences-between-the-systems)<!-- end --> |
| `unlink()`, `rename()` | Fail with `EBUSY`. The container can change the content, but not remove the file |

The file is looked up each time that it is opened. If the host replaces it with another one, the container sees the new one when it opens it again. If the host removes it, `open()` fails with `ENOENT`, also with `O_CREAT`.

[Symbolic links](#symbolic-links) in `src` are only followed when the container is created.

Two containers can use the same file. There are no locks: they have to agree about who writes what.

## A directory

The runtime engine serves it, in the same way as for `-v`. The container can do everything that is possible with [its files](../../../containers/WritingContainers.md#files), and it cannot leave the directory. With `ro`, everything that would change something fails with `EROFS`.

- The path in the container cannot have `:`.
- It can be mounted on `/`, but not together with the capability `filesystem`, which does the same.
- If it does not exist anymore when the container starts, the container ends with the exit code 127. With the [programs of Linux](#differences-between-the-systems), it does not start, except if there are [only directories](#only-directories).

### Only directories

If everything that a container has are directories without `ro`, from `bind`, `-v` or `filesystem`, then the runtime engine serves them alone. This is a little faster<!-- only: nuttx, zephyr -->, and on NuttX and Zephyr it does not need `CONFIG_OCRE_VFS`<!-- end -->. There are some differences:

- The directories that lead to a mounted one do not exist for the container. For example, with only `/srv/data`, it cannot list `/` or `/srv`. It also does not see `data` in the list of a directory that is mounted on `/srv`, but it can open `/srv/data`.
- A [symbolic link](#symbolic-links) in `src` is followed again each time that the container starts.
- If the source does not exist when the container starts, it always ends with the exit code 127. So a [restart policy](../../cli/ocre.md#ocre-container-create) tries it again, for example until a USB stick is there.

## Devices

A character device works too, such as a serial port.<!-- only: nuttx, zephyr --> This is for Linux and NuttX, because Zephyr has no such devices. A serial port was not tested on NuttX.<!-- end -->

| Function | What it does |
|----------|--------------|
| `read()`, `write()` | Wait until the device is ready. With `O_NONBLOCK`, they fail with `EAGAIN` |
| `poll()` | Waits for the device |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device |
| `ftruncate()` | Fails with `EINVAL` |

On Linux, `close()` of a serial port waits until the output is sent. If the port has flow control (`crtscts`) and the other side does not take the data, this can last up to 30 seconds by default, also when the container is killed. With the Ocre Library, no other container can start or end during this time.

`ioctl()` and the functions of `termios.h` do not reach the device. Configure it in the host, for example on Linux with `stty -F /dev/ttyUSB0 115200 raw -echo`.

## Symbolic links

If `src` is one, or if there is one in its path, the container gets what it leads to. The links are followed when the container is created. With the programs of Linux, this happens again each time that it starts.<!-- only: nuttx, zephyr --> NuttX has symbolic links too, and Zephyr does not.<!-- end -->

After that, they are not followed anymore: if a part of the path of a file is replaced by a link later, the container cannot open the file. If the link was already there, and the host changes where it leads to, the container still gets the old file.

**`src` should not be inside of a directory that a container can write.** This container could put a symbolic link in its place. It is not followed while the container runs, but the next time that the container is created or started.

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
| `read()`, `write()`, `ftruncate()` and the ones with a position | `EFBIG` or `EINVAL` | The position or the size is larger than what the file system allows |

If `src` is something else, such as a socket or a pipe, the container is not created.

## Differences between the systems

| | Linux | NuttX <!-- only: nuttx --> | Zephyr <!-- only: zephyr --> |
|---|---|---|---|
| `src` | A path such as `/srv/data` | A path of NuttX, such as `/data/app.conf` | A path of the file system of Zephyr, such as `/lfs/app.conf` |
| [Devices](#devices) | Yes | Yes, such as `/dev/gpio2`. With `O_NONBLOCK`, the driver of the device decides if `read()` waits. The one for pseudo terminals needs [our correction](../../../contributing/ChangesInNuttx.md) for this, otherwise it always waits | No, there are none |
| [Symbolic links](#symbolic-links) in `src` | Yes | Yes, if the file system has them | No, there are none |
| When `src` is looked up | When the container is created. The [daemon](../../modes/daemon.md) and [daemonless](../../modes/daemonless.md) programs do it again each time that it starts. If it does not exist then, the container does not start, or [ends immediately](#only-directories) | When the container is created | The same |
| What was written, but not saved with `fsync()` or `close()` | The other programs and containers see it at once. The system saves it after some time | With some file systems, such as littlefs, nobody else sees it. `stat()` with the path also shows the old size, but `fstat()` the new one. And a file that is already open never shows what others save later: open it again. It is lost if the power fails. With littlefs, also if a `write()` of this file fails because [the flash is full](#a-full-flash) | The same |
| Time of the last change | Yes | Depends on the file system | Always 0 |
| In a directory: `rename()` and `unlink()` of a file that is open | Yes | Yes, with littlefs | Fail with `EBUSY` |
| How many files of a directory can be open | The limit of the system | The [limit](../../../building/application/NuttxConfiguration.md#limits) of all the programs together | The [limit](../../../building/application/ZephyrConfiguration.md#limits) of all the containers together. After it, `open()` fails |
| Option of the build | None, it is always there | `CONFIG_OCRE_VFS_BIND`. Enabled by default with `CONFIG_OCRE_FILESYSTEM` | The same <!-- only: nuttx, zephyr --> |

If `src` is a single file, it is a virtual file. So each time that it is open counts for the [limit of each container](../Mounting.md#what-the-container-can-do).

A program that keeps a file open for a long time, such as one that writes a log, has to call `fsync()`. On Linux, this is easy to forget, because everything seems to work without it.

<!-- only: nuttx, zephyr -->
### A full flash

If there is no space anymore, `write()` fails with `ENOSPC`, and littlefs forgets everything that the program has written to this file since the last `fsync()`. A new file is then empty. So a program that collects data has to call `fsync()` after each part that it does not want to lose. Everything else in the flash stays as it was.

The images, the containers and the [volumes](../../cli/ocre.md#volumes) of Ocre are in the same flash, so there is no space for new ones either. The containers that exist can still run. To get space back, remove [images that nobody uses](../../Images.md#remove-an-image), containers or volumes.
<!-- end -->

## Examples

### A configuration file

The container can read its configuration, but not change it. The program is [`show.c`](../Mounting.md#special-characters).

Write the file, and run the container:

<!-- run: linux, nuttx -->

```sh
echo 'name = kitchen' > /tmp/app.conf
ocre run --rm -D /etc/app.conf=bind,src=/tmp/app.conf,ro show:1.0 /etc/app.conf
```

```
name = kitchen
```

<!-- only: nuttx, zephyr -->

On Zephyr, the shell has no `echo` with `>`, but `fs write`. It writes bytes, as hexadecimal numbers. These are `hello` and the end of the line:

<!-- run: firmware -->

```sh
fs write /lfs/app.conf 68 65 6c 6c 6f 0a
ocre run --rm -D /etc/app.conf=bind,src=/lfs/app.conf,ro show:1.0 /etc/app.conf
```

```
hello
```

<!-- end -->

### A directory that is read-only

The container can still change the files if they are also in a mount without `ro`. [Mounting](../Mounting.md#security) has an example.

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
ocre-image build -t change:1.0 -o change.tar change.wasm
```

Then load `change.tar`, as in the [first example](../README.md#the-first-example).

Run it with a directory that already exists:

<!-- run: linux, nuttx -->

```sh
mkdir -p /tmp/shared
ocre run --rm -D /data=bind,src=/tmp/shared,ro change:1.0
```

```
create a file: Read-only file system
create a directory: Read-only file system
list the directory: it worked
```

On Zephyr, it is the same with a directory such as `/lfs/shared`. The command `fs mkdir` creates it. <!-- only: nuttx, zephyr -->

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
ocre-image build -t ask:1.0 -o ask.tar ask.wasm
```

Then load `ask.tar`, as in the [first example](../README.md#the-first-example).

With a device that answers `1.2`, on Linux:

<!-- run: serial -->

```sh
stty -F /dev/ttyUSB0 115200 raw -echo
ocre run --rm -D /dev/device=bind,src=/dev/ttyUSB0 ask:1.0
```

```
The device answered: 1.2
```

<!-- only: nuttx, zephyr -->

### A pin of NuttX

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
ocre-image build -t pulse:1.0 -o pulse.tar pulse.wasm
```

Then load `pulse.tar`, as in the [first example](../README.md#the-first-example).

<!-- not run: it needs a board with GPIO -->

```sh
ocre run --rm -D /dev/output=bind,src=/dev/gpio2 pulse:1.0
```

For `poll()`, set `CONFIG_DEV_GPIO_NPOLLWAITERS` to 2 or more. Ocre itself needs one of them. With the default of 1, `poll()` returns immediately with `POLLHUP`.

<!-- end -->
