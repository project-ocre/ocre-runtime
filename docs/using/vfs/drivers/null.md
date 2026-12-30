<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# null

A file that is always empty, and that discards what is written to it, like `/dev/null` on Linux. Use it for a program that always writes to a file, when nobody needs this file.

It is the same on Linux, NuttX and Zephyr. On the last two, it needs `CONFIG_OCRE_VFS_NULL`, which is enabled by default with `CONFIG_OCRE_VFS`. <!-- only: nuttx, zephyr -->

**Stable:** what the container reads and writes here does not change in a later version of Ocre. Check [stable and experimental](../README.md#stable-and-experimental).

The [protocol](../protocols/README.md) of this file is [`null`](../protocols/null.md). If an image needs it, Ocre mounts this driver by itself. With a warning, the driver can also take the place of another protocol that is one file.

## Options

It has none:

```
-D PATH=null
```

## Functions

| Function | What it does |
|----------|--------------|
| `open()` | Always works, for reading, for writing or both. `O_NONBLOCK`, `O_APPEND` and `O_TRUNC` have no effect |
| `read()` | Returns 0, the end of the file |
| `write()` | Returns the size, and discards the data |
| `poll()` | It can always be read and written |
| `lseek()`, `pread()`, `pwrite()` | Fail with `ESPIPE` |
| `stat()`, `fstat()` | A character device, with the size 0 |
| `ftruncate()` | Fails with `EINVAL` |

It never waits. There are no other errors than the [usual ones](../Mounting.md#what-the-container-can-do).

## Example

This program writes its messages to a file, and only the result to its output. Save it as `verbose.c`:

<!-- file: verbose.c -->

```c
#include <stdio.h>

int main(void)
{
	FILE *log = fopen("/var/log/app.log", "w");
	int sum = 0;

	if (!log) {
		perror("/var/log/app.log");
		return 1;
	}

	for (int i = 1; i <= 100; i++) {
		sum += i;
		fprintf(log, "added %d: %d\n", i, sum);
	}

	/* If the file cannot be written, this is where the program notices it */

	if (fclose(log)) {
		perror("/var/log/app.log");
		return 1;
	}

	printf("The sum is %d\n", sum);

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o verbose.wasm verbose.c
ocre-image build -t verbose:1.0 -o verbose.tar verbose.wasm
```

Then load `verbose.tar`, as in the [first example](../README.md#the-first-example).

The log is not needed here:

<!-- run: linux, firmware, nuttx -->

```sh
ocre run --rm -D /var/log/app.log=null verbose:1.0
```

```
The sum is 5050
```
