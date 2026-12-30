<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Writing a VFS driver

A driver serves [virtual files](../../using/vfs/README.md) with functions of your application. This page shows how to write one, step by step. It works in the same way on Linux, NuttX and Zephyr.

The application needs the Ocre Library, and gives the files to a container as in [Virtual files in the library](VirtualFiles.md). To add a driver to the programs and the firmware of Ocre instead, check [how they work inside](../../how-it-works/VirtualFiles.md#add-a-driver-to-ocre).

**Experimental:** the interface for drivers, `<ocre/vfs.h>`, can still change in a later version of Ocre. Then your driver has to change too. Check [stable and experimental](../../using/vfs/README.md#stable-and-experimental).

## What we make

The application measures a temperature, and the containers want to know it. So the driver is called `temperature`:

```
-D /dev/room=temperature,unit=celsius
```

- The first read gives the last value, as text, such as `21.5`.
- Each read after this waits for a new value.
- The option `unit` can be `celsius`, which is the default, or `fahrenheit`.

The file `temperature.h` is what the application sees:

<!-- file: temperature.h -->

```c
#include <ocre/vfs.h>

extern const struct ocre_vfs_driver temperature_driver;

/* Gives a new value to the containers, in thousandths of a degree Celsius. Can be called from any thread. */

void temperature_set(int value);
```

The next sections are the parts of `temperature.c`, one after the other.

## The state

A driver has up to three kinds of data:

| Data | Here | Exists |
|------|------|--------|
| Of the driver | The value, and the list of open files | Always |
| Of each mount: one option `-D` of one container | The unit | From `mount()` to `unmount()` |
| Of each open file | Which value was read last | From `open()` to `close()` |

<!-- file: temperature.c -->

```c
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "temperature.h"

struct temperature_mount {
	bool fahrenheit;
};

struct temperature_file {
	struct ocre_vfs_file *file;
	const struct temperature_mount *mount;
	unsigned int seen; /* The number of the value that was read last */
	struct temperature_file *next;
};

/* The application and all the containers use these at the same time */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct temperature_file *files;
static int current;
static unsigned int number; /* Of the current value. 0 if there is none yet. */
```

## The options

`mount()` is called when a container is created. It checks the options, and can store a pointer for the other functions. If it fails, the container is not created. So a user notices a mistake at once, and not when the container opens the file.

<!-- file: temperature.c -->

```c
static int temperature_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *unit = ocre_vfs_option(options, "unit");

	if (unit && strcmp(unit, "celsius") && strcmp(unit, "fahrenheit")) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The unit is celsius or fahrenheit, and not '%s'", unit);
		return -EINVAL;
	}

	struct temperature_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->fahrenheit = unit && !strcmp(unit, "fahrenheit");
	*mnt = mount;

	return 0;
}
```

Ocre has already refused options that are not in the list `.options`, which comes at the end. The texts of the options are only valid in `mount()`: copy what you need later. For a number, use `ocre_vfs_option_number()`, which also checks its limits, and tells the user if it is not valid.

If something is wrong, set the reason with `ocre_error_set()`, and return a negative `errno` value. The user gets this text from the `ocre` command, or your application from `ocre_context_create_container()`:

```text
Failed to create container: The unit is celsius or fahrenheit, and not 'kelvin'
```

Write one sentence for the user, and not the same to the log. Without a reason, the user only gets the text of the `errno` value, such as `Cannot mount '/dev/room=temperature,unit=kelvin': Invalid argument`. `error` can be `NULL`, and `ocre_error_set()` accepts this.

Whatever `mount()` allocates, `unmount()` frees. Ocre calls it after all the files were closed.

## Open and close

<!-- file: temperature.c -->

```c
static int temperature_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct temperature_file *data = calloc(1, sizeof(*data));

	if (!data) {
		return -ENOMEM;
	}

	data->file = file;
	data->mount = mnt;
	file->data = data;

	pthread_mutex_lock(&lock);
	data->next = files;
	files = data;
	pthread_mutex_unlock(&lock);

	return 0;
}

static void temperature_close(struct ocre_vfs_file *file)
{
	struct temperature_file *data = file->data;
	struct temperature_file **item = &files;

	pthread_mutex_lock(&lock);

	while (*item != data) {
		item = &(*item)->next;
	}

	*item = data->next;
	pthread_mutex_unlock(&lock);

	free(data);
}
```

Without the function `stat()`, the mount is one file, and nothing can be below it. So `path` is always `""` here.

There is no `write()` in this driver. So Ocre refuses to open the file for writing, with `EACCES`.

## Read, without waiting

This is the most important rule: **a function of a driver never waits.** If there is nothing to read, it returns `-EAGAIN`:

<!-- file: temperature.c -->

```c
static ssize_t temperature_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct temperature_file *data = file->data;
	char text[16];

	pthread_mutex_lock(&lock);

	int value = current;
	const unsigned int value_number = number;

	pthread_mutex_unlock(&lock);

	if (value_number == data->seen) {
		return -EAGAIN;
	}

	if (data->mount->fahrenheit) {
		value = value * 9 / 5 + 32000;
	}

	const int len = snprintf(text, sizeof(text), "%s%d.%d\n", value < 0 ? "-" : "", abs(value) / 1000,
				 abs(value) / 100 % 10);

	/* Do not lose the value. The container can try again with a larger buffer. */

	if ((size_t)len > size) {
		return -EMSGSIZE;
	}

	memcpy(buffer, text, len);
	data->seen = value_number;

	return len;
}
```

Ocre does the waiting. It calls `read()` again when something has changed. For this, the driver needs two more functions.

`poll()` says what is possible now. It must agree with the others: if it says that the file can be read, `read()` must not return `-EAGAIN`:

<!-- file: temperature.c -->

```c
static int temperature_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct temperature_file *data = file->data;

	pthread_mutex_lock(&lock);
	const bool ready = number != data->seen;
	pthread_mutex_unlock(&lock);

	return ready ? OCRE_VFS_READ : 0;
}
```

And when the answer of `poll()` changes, the driver calls `ocre_vfs_notify()` for each file. Here, this is when the application has a new value:

<!-- file: temperature.c -->

```c
void temperature_set(int value)
{
	pthread_mutex_lock(&lock);

	current = value;
	number++;

	/* With the lock, so that no file can be closed in the middle */

	for (const struct temperature_file *data = files; data; data = data->next) {
		ocre_vfs_notify(data->file);
	}

	pthread_mutex_unlock(&lock);
}
```

If you forget the notification, the driver seems to work, but slowly: Ocre looks again after one second.

## The structure

<!-- file: temperature.c -->

```c
static const char *const temperature_options[] = {"unit", NULL};

const struct ocre_vfs_driver temperature_driver = {
	.name = "temperature",
	.options = temperature_options,
	.mount = temperature_mount,
	.unmount = free,
	.open = temperature_open,
	.close = temperature_close,
	.read = temperature_read,
	.poll = temperature_poll,
};
```

Only the functions that make sense are needed. The smallest driver, [`null`](../../using/vfs/drivers/null.md), has only `read()` and `write()`.

## Say which protocol it serves

An image does not name a driver. It says what it needs with a [protocol](../../using/vfs/protocols/README.md), such as `connection`. These three members of `struct ocre_vfs_driver` tell Ocre what your driver serves. All of them are optional, and our example has none:

| Member | What it is |
|--------|------------|
| `protocols` | A list of the protocols that the driver can serve, with `NULL` at the end. The message for a user who has forgotten the option names the drivers from these lists |
| `protocol()` | Which one it serves with these options, and its words, such as `connection,ro`. Ocre calls it after `mount()`. The text must be valid until `unmount()`. Without this function, it is always the first one of the list |
| `flags` | `OCRE_VFS_READ_ONLY` if nothing in its files can ever be changed. Then a program that tries it gets the error `EROFS`. `OCRE_VFS_REACHES_NOTHING` if the file gives nothing from outside of the container. Then Ocre [mounts it by itself](../../containers/ImageFormat.md#automatic-mounts) for an image that needs the protocol |

Without `protocols`, the driver has a protocol of its own, with the name of the driver. But an image can only need a protocol of Ocre, or one with a dot in its name. Otherwise, the container is not created: `The image needs a newer Ocre: it does not know the protocol 'temperature' ('room')`. So if an image has to name our example, add this list, and `.protocols = temperature_protocols` in the structure. Then the need is `/dev/room=com.example.temperature`:

```c
static const char *const temperature_protocols[] = {"com.example.temperature", NULL};
```

There are two kinds of names:

- **A name without a dot belongs to Ocre,** such as `connection`. Your driver can serve it, if it does everything that the page of the protocol says. For example, a driver for a serial connection that you write can serve `connection`, and then all the images that need one can use it:

  ```c
  static const char *const protocols[] = {"connection", NULL};
  ```

- **A new protocol of your own has a name with a dot,** such as `com.example.camera`. Use a domain that belongs to you. Then it never has the same name as another one. Write down what the program can rely on, because this is what the protocol is. If you change it so that an old program does not work anymore, use a new name, such as `com.example.camera/2`. A driver can serve both.

Only set `OCRE_VFS_REACHES_NOTHING` if a container cannot do any harm with the file, and cannot find out anything with it. A temperature is already something from outside. The drivers `null`, `random`, `timer` and `timerfd` have this flag.

The name `image` is reserved for the driver for the [files of an image](../../how-it-works/VirtualFiles.md#the-files-of-an-image).

## Register it

The application adds the driver with `ocre_vfs_register_driver()`, before it creates containers. This `main.c` simulates a room that gets warmer:

<!-- file: main.c -->

```c
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "temperature.h"

int main(void)
{
	const char *devices[] = {"/dev/room=temperature", NULL};
	const struct ocre_container_args arguments = {.devices = devices};
	int value = 21500;

	if (ocre_vfs_register_driver(&temperature_driver) || ocre_initialize(NULL)) {
		return EXIT_FAILURE;
	}

	temperature_set(value);

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	struct ocre_container *container =
		context ? ocre_context_create_container(context, "room:1.0", NULL, true, &arguments, NULL) : NULL;

	if (!container || ocre_container_start(container, NULL)) {
		return EXIT_FAILURE;
	}

	while (ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING) {
		sleep(1);
		value += 500;
		temperature_set(value);
	}

	ocre_destroy_context(context);
	ocre_deinitialize();

	return EXIT_SUCCESS;
}
```

The program in the container, `room.c`, does not know any of this:

<!-- file: room.c -->

```c
#include <stdio.h>

int main(void)
{
	FILE *room = fopen("/dev/room", "r");
	char line[16];

	if (!room) {
		perror("/dev/room");
		return 1;
	}

	for (int i = 0; i < 3 && fgets(line, sizeof(line), room); i++) {
		printf("It is %s", line);

		/* If the output is not a terminal, the C library would keep it until the end */

		fflush(stdout);
	}

	return 0;
}
```

```sh
/opt/wasi-sdk/bin/clang -Os -Wl,--strip-all -o room.wasm room.c
ocre-image build -t room:1.0 -o room.tar room.wasm
```

To build the application, add the driver to it.

On Linux, start with the project of [Linux application](CustomLinuxApplication.md), and use this in its `CMakeLists.txt`. The interface of the drivers is in the library `OcreVfs`:

```cmake
add_executable(app main.c temperature.c)
target_link_libraries(app PRIVATE OcreCore OcreVfs)
```

On NuttX, add the file to the `Makefile` of [your application](CustomNuttxApplication.md). The virtual files are already enabled, and there is no library to link:

```makefile
MAINSRC = main.c
CSRCS = temperature.c
```

On Zephyr, do the same as on Linux with the target `app` of [your application](CustomZephyrApplication.md), and set `CONFIG_OCRE_VFS=y`.

The working directory needs the image `room:1.0`. [Ocre Library](OcreLibrary.md#a-first-container) shows how to load it. Then the application prints:

<!-- output: main -->

```
It is 21.5
It is 22.0
It is 22.5
```

## The rules

### Never wait

- No function of a driver waits: not for data, not for a server, not for a lock that somebody holds for long. While it runs, no other function of a driver can run for this container.
- So the container can be killed while it waits, and `poll()` works with the driver and other files together.
- If you need a function of the system that waits, call it in a thread of the driver, and then `ocre_vfs_notify()`. Think about what happens if the file is closed before the thread ends.

### Tell when something changes

There are three ways, and a driver can use all of them:

| What changes `poll()` | What to do |
|-----------------------|------------|
| Something in the driver, such as a new value | Call `ocre_vfs_notify()` |
| The time | Store how long to wait in `timeout`, in `poll()`. `ocre_vfs_now()` is the clock. The driver [`timer`](../../using/vfs/drivers/timer.md) only needs this |
| A socket or a file descriptor of the host | Call `ocre_vfs_watch()` in `poll()`, and `ocre_vfs_unwatch()` before closing it. This is what [`tcp_client`](../../using/vfs/drivers/tcp_client.md) does |

`ocre_vfs_notify()` cannot be called from an interrupt. On NuttX, use `work_queue()` there, for a function that calls it. On Zephyr, submit a work item with `k_work_submit()` in the same way.

### Locks

- Ocre never calls two functions of a driver at the same time for the same container. So what belongs to one mount or one file does not need a lock, if only the functions of the driver use it.
- Everything else does: what several containers have in common, and what your own threads use.
- `ocre_vfs_notify()` can be called with your lock held, and also from a function of the driver. It never calls the driver.
- Never call `ocre_vfs_notify()` for a file after `close()` has returned. Hold a lock for both, as in the example.

### Who frees what

| Allocated in | Freed in |
|--------------|----------|
| `mount()` | `unmount()`. If `mount()` fails, it frees everything itself |
| `open()` | `close()`. If `open()` fails at once, it frees everything itself. If it fails after it has returned `-EAGAIN`, Ocre calls `close()` |

The strings that a driver gets are only valid until the function returns.

### Keep the contexts separate

Only a driver that connects containers needs this. A context is a working directory with its containers, for example the ones of one daemon. Whoever creates containers in one of them does not expect that the containers of another one can reach them.

In the driver of this page, all the containers get the same temperature, so there is nothing to separate. But if one container could write a value for others, each context would need its own value. `ocre_vfs_context_workdir()` tells which one it is:

```c
static int shared_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *context = ocre_vfs_context_workdir(options);

	if (!context) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The driver 'shared' needs a context");
		return -EINVAL;
	}

	/* find_value() looks for the value with this name in a list, and creates it if there is none */

	*mnt = find_value(context);

	return *mnt ? 0 : -ENOMEM;
}
```

- It is only valid in `mount()`, as the options are.
- It is `NULL` if there is no context, as in the tests of Ocre for the drivers. With the Ocre Library, there is always one.
- In an application with the Ocre Library, on NuttX and on Zephyr, all the containers are in the same process, so a list in memory is enough. With the [daemon](../../using/modes/daemon.md) on Linux and with [daemonless](../../using/modes/daemonless.md), each container has its own process. Then the driver needs something in this directory, such as a socket.
- Do not give the container access to this directory.

### Do not trust the container

- The buffers are always valid, and have the size that is given.
- Everything else can have any value: the content, the size, the offset. The container can even change the content while the driver reads it. So copy it first, and then check it.
- Limit what a container can use: memory, threads, sockets. It can open and close the file as fast as possible.

### Make it easy to use

- Use text, such as `21.5` or `every 1000`. Then people can try the driver with simple programs, and every language can use it.
- If there are messages, one read returns one message. If the buffer is too small, return `-EMSGSIZE`, and keep the message.
- To configure something, use another file in the same directory, such as `ctl`. `ioctl()` does not reach a driver.
- If the file has a content with a position, return `OCRE_VFS_REGULAR_FILE` in `stat()`. Then `read()` and `write()` have the offset. For all the other types, the offset has no meaning.

## The interface

The comments in `src/vfs/include/ocre/vfs.h` describe all the functions and types. They are also in the [API reference](../../contributing/RenderDocs.md) of the rendered documentation. Beyond this example, a driver can have:

- **A number for an open file**, with `file_stat()` and its `id`. The container gets it with `fstat()` in `st_ino`, for example to find the file in a directory of the driver. Without it, Ocre makes a number from the path. The driver [`net`](../../using/vfs/drivers/net.md#sockets-the-own-and-the-other-address) uses it.
- **Directories**, with `stat()` and `readdir()`. The path in `open()` then says which file it is.
- **Files that take time to open**, such as connections. `open()` returns `-EAGAIN`, and is called again.
- **Servers**, with `accept()`, such as [`tcp_server`](../../using/vfs/drivers/tcp_server.md).
- **Something that only one container can have**, such as a pin. `mount()` returns `-EBUSY` if another one has it. For the programs of Linux, `conflict()` also compares the options with the ones of a container that [does not run](../../how-it-works/VirtualFiles.md#a-container-that-does-not-run).
- **A directory of the host**, with `directory()`. The runtime engine serves it.
- **Data that has to be saved**, with `sync()`, which is `fsync()` of the container. Without it, `fsync()` succeeds and does nothing.

The drivers of Ocre in `src/vfs/drivers` are more examples.

## Test it

Errors in a driver are in the process of Ocre, and not in the container. So test at least this, also with the [sanitizers](../../contributing/tests/README.md#sanitizers):

- Read with a buffer of one byte, and write nonsense.
- Open the file twice in the same container, and in two containers.
- Read while there is nothing, and kill the container. It must end immediately.
- Close the file in one thread while another one reads it.
- Wait with `poll()` for this file and for the standard input together.
- Start the same container several times, and remove it. Nothing may be lost.

`tests/system/vfs.c` and `tests/system/apps/vfs.c` do this for the drivers of Ocre. The example of this page is one of the tests.
