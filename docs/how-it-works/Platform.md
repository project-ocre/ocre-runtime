<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Platform

This page is for anyone who wants to run Ocre on another operating system, or to change how it uses the current ones. It lists what Ocre needs from the system, and the functions that each platform must provide. The code is in `src/platform`, and the headers of these functions in `src/platform/include/ocre/platform`.

Ocre targets a POSIX-like operating system and makes heavy use of the POSIX API.

Each container runs in a thread that is created with `pthread(3)`.

Most of the API of the Ocre Library can be used from several threads at the same time: [Design](Design.md#library-contexts-and-containers) has the exceptions. This needs `pthread_mutex(3)` and `pthread_cond(3)`.

The code of Ocre does not use `pthread_kill(3)` to stop a container, because it is not reliable on all the systems. The built-in runtime engine uses it on Linux and NuttX, to wake up a container that waits.

This subset of the POSIX API is available in most modern RTOS.

## Runtime engine

The built-in runtime engine uses the WebAssembly Micro Runtime (WAMR) to run the containers. WAMR has its own code for each operating system, which is not a part of Ocre.

Check the [WAMR porting guide](https://github.com/bytecodealliance/wasm-micro-runtime/blob/main/doc/port_wamr.md) for what it needs from a system.

## Container loading

Each platform decides how the program of an image is loaded into the memory. It is a part of the layer, a tar file, so the runtime engine gets the file, the offset and the size.

The following functions must be available in the platform:

- `void *ocre_platform_load_file(const char *path, uint64_t offset, size_t *size)`: should make a part of the file specified in `path` available in a linear memory: `*size` bytes after `offset`, or everything after it if `*size` is 0. A program is only a part of the file of its image. If the file does not have this part, it should fail. This is usually implemented as `mmap(2)` or `open(2)` then `malloc(3)` and `read(2)`
- `int ocre_platform_unload_file(void *buffer, size_t size)`: should release whatever was acquired by `ocre_platform_load_file`. This is usually implemented as `munmap(2)` or `free(3)`

Check `file_mmap.c`, `file_alloc_read.c` and `file_alloc_fread.c` in `src/platform/posix` for reference implementations.

## User memory

The memory of the images and of the containers can be allocated in another way than the rest, depending on the platform. For example, it can be in an external RAM.

The following functions must be available in the platform:

- `void *ocre_platform_malloc(size_t size)`: should allocate memory of the specified size. This is usually implemented as `malloc(3)`
- `void ocre_platform_free(void *p)`: should release the memory allocated by `ocre_platform_malloc`. This is usually implemented as `free(3)`
- `void *ocre_platform_realloc(void *p, size_t size)`: should reallocate the memory allocated by `ocre_platform_malloc`. This is usually implemented as `realloc(3)`

Check the files in `src/platform/*/memory.c` for reference implementations.

## Images

`src/ocre/oci` reads the images, and is the same on all the systems. It needs these functions, so a new platform must provide all of them:

- `ocre_platform_sha256_*()`: the SHA-256 hash of data that arrives in parts, to compare it with the digests. For now, all the systems use the same small implementation in `src/ocre/sha256`. These functions exist so that a system can use its own library or hardware instead
- `int ocre_platform_get_free_space(const char *path, uint64_t *size)`: how much can still be written to this file system. Ocre refuses an image that does not fit before it stores the large parts. If the system does not know it, the function returns a negative value, and the image is stored until the space ends. This is `statvfs(3)` on Linux, `statfs()` on NuttX and `fs_statvfs()` on Zephyr
- `int ocre_platform_reserve_space(int fd, uint64_t size)`: takes the space for a file before it is written, so nothing else can take it. It fails with `ENOSPC` if there is not enough. If the system or the file system cannot do this, it does nothing and returns 0, and only the free space is compared. It must not be implemented with zeros that are written, or with `ftruncate(2)`: littlefs never writes in the same place again, so the image would need the space twice

Two more groups are only needed for a part of this, and are in the [table below](#other-functions):

- `download.h`, to download images from a registry. An application that only loads images from files can leave it out.
- `ecdsa.h`, to check the [signatures](../using/SignedImages.md).

## Random numbers

The following function must be available in the platform. It is used for the containers that are created without a name:

- `int ocre_platform_random(void *buffer, size_t size)`: should fill the buffer with random numbers, and return 0. This is usually implemented as `getrandom(2)`. If the numbers are the same after each boot, Ocre still works.

The driver [`random`](../using/vfs/drivers/random.md) of the virtual files needs another one:

- `int ocre_platform_random_try(void *buffer, size_t size, bool secure)`: the same for a container, but it never waits until the system is ready. With `secure`, it must not return numbers that others can predict: it fails with `-EAGAIN` if the system is not ready yet, and with `-ENOTSUP` if it never will be.

Check the files `random.c` and `random_try.c` in `src/platform/*` for reference implementations.

## Other functions

Each of these headers is in `src/platform/include/ocre/platform`, and its comments describe the functions:

| Header | Functions | What they are for |
|--------|-----------|-------------------|
| `lock.h` | `ocre_platform_lock_directory()`, `ocre_platform_unlock_directory()` | Only one process at a time can have a context in a [working directory](StateInformation.md). On Zephyr, which has a single program and no locks for files, they keep a list in memory |
| `rename.h` | `ocre_platform_rename_new()` | Gives a new name to a file or directory, but only if nothing has this name yet. On Linux, this is one step for all the processes |
| `clock.h` | `ocre_platform_clock_delay()` | How far the clocks of the system can be behind the ones of a container, so that a timer never ends too early. This is one step of the clock on Zephyr, and 0 on the other systems |
| `lstat.h` | `ocre_platform_lstat()` | As `lstat(2)`. On a system without symbolic links, it is `stat(2)` |
| `at.h` | `openat()`, `fdopendir()`, `fstatat()`, `unlinkat()`, `renameat()` | The functions of POSIX for names in a directory that is open. Ocre removes the files of a container with them: a container can create symbolic links, and nothing outside of its directory must be removed. This header only includes the ones of the system. Zephyr does not have the functions yet, so there Ocre has simple ones, which use paths. This is enough without other processes and without symbolic links. Each platform has its own header, as for `event.h` |
| `path.h` | `ocre_platform_absolute_path()`, `ocre_platform_real_path()` | The absolute path of a file or directory. On a system without a current directory, the first one only copies the path. The second one is without links, so that two paths can be compared |
| `empty_input.h` | `ocre_platform_open_empty_input()`, `ocre_platform_close_empty_input()` | The input of a detached container, which is always at its end. This is usually implemented as `open(2)` of `/dev/null`. On Zephyr, it is the standard input, because it never has anything to read |
| `access.h` | `ocre_platform_may_read_directory()`, `ocre_platform_is_private()` | The first one tells if the user of this process can read the source of a mount, and the second one if nobody else can use a file with a key. On a system without users, both are always true |
| `download.h` | `ocre_platform_downloads_open()`, `ocre_platform_download()`, `ocre_platform_downloads_close()` | Download files, for `ocre_context_download_image()` and `ocre_context_pull_image()`. They are in their own library, because not all the programs need it |
| `stream.h` | `ocre_platform_wait_for_space()`, `ocre_platform_open_stream()`, `ocre_platform_is_stream()` | The first one waits until an output takes more data, on all the systems. The second one makes a file descriptor that calls functions, for the logs of the containers in RAM. It is only on NuttX and Zephyr, and the last one only on Zephyr |
| `tls.h` | `ocre_platform_tls_open()` and others | The encryption of the [remote control](../using/RemoteControl.md). `src/platform/posix/tls.c` uses OpenSSL, and `src/platform/common/tls_mbedtls.c` uses Mbed TLS. For a system without encryption, there is `src/platform/common/tls_none.c` |
| `ecdsa.h` | `ocre_platform_ecdsa_check_key()`, `ocre_platform_ecdsa_hash()`, `ocre_platform_ecdsa_verify()` | The [signatures of the images](../using/SignedImages.md). Each platform has its own `ecdsa.c`: Linux uses OpenSSL, NuttX uses Mbed TLS 3, and Zephyr uses the PSA functions of Mbed TLS 4. A build without `CONFIG_OCRE_SIGNATURE_P384` and `CONFIG_OCRE_SIGNATURE_P521` does not need them |
| `terminal.h` | `ocre_platform_terminal_open()`, `ocre_platform_terminal_close()`, `ocre_platform_is_terminal()`, `ocre_platform_read_available()`, `ocre_platform_terminal_read()`, `ocre_platform_signals_hold()`, `ocre_platform_signals_release()` | The terminal of the user, while they are attached to a container: it gives every key at once, and is restored at the end, also if a signal ends the program. Each platform has its own header, as for `event.h` |
| `local.h` | `ocre_platform_local_listen()`, `ocre_platform_local_connect()`, `ocre_platform_wait()` and others | The connection between the client and the [server](ControlProtocol.md), and the files that the client sends along. It is a local socket on Linux and NuttX. On Zephyr, it is an object in memory, because a socket cannot carry files there |
| `getopt.h` | `ocre_platform_getopt_get()` | What `getopt()` has found, for the shell. On Zephyr, each thread has its own values. Each platform has its own header, as for `event.h` |
| `fork.h` | `ocre_platform_at_fork()` | What the client library does at a `fork()`. On NuttX it does nothing, and Zephyr does not need the file |
| `local_address.h` | The functions for the address of a local socket | Linux and NuttX, where the `ocre` command uses one to find its server |
| `process_name.h` | `ocre_platform_set_process_name()` | The name of a process in `ps`. Only on Linux, where a container is a process |
| `peer.h` | `ocre_platform_check_peer()`, `ocre_platform_explain_access()` | Tells if the client can trust who listens. On a system without users, there is nothing to check |
| `event.h` | `ocre_platform_event_create()`, `ocre_platform_event_raise()`, `ocre_platform_event_drain()` | A file descriptor that wakes up a thread in `poll()`, for the [core of the virtual files](VirtualFiles.md). This header is not in the same directory: each platform has its own, such as `src/platform/zephyr/include/ocre/platform/event.h` |
| `threads.h` | `ocre_platform_wait_container_threads()`, `ocre_platform_lower_priority()`, `ocre_platform_set_priority()` | The first one waits until the threads that the containers created have ended in the system, before the runtime engine is destroyed. Only Zephyr needs it. The others give the thread of a container a lower priority than the one of whoever controls it, while its program runs. On Linux, they do nothing. Each platform has its own header, as for `event.h` |
| `socket.h` | `ocre_platform_bind_to_interface()`, `ocre_platform_keep_alive()` | For the drivers of the virtual files for the network |
| `gpio.h` | `ocre_platform_gpio_open()` and others | The pins of the board, for the driver [`gpio`](../using/vfs/drivers/gpio.md). On Linux, there is also `ocre_platform_gpio_conflict()`, because nobody [holds the pin](VirtualFiles.md#a-container-that-does-not-run) of a container that does not run |
| `mmio.h` | `ocre_platform_mmio_open()`, `ocre_platform_mmio_close()` | The registers of a device, for the driver [`mmio`](../using/vfs/drivers/mmio.md). Only on Linux, in `src/platform/linux`, because there a program has to map them first |

The drivers `messages`, `stream` and `pipe` of the virtual files connect containers, and there are two ways to do it. A new platform has to choose one:

| Code | How | For |
|------|-----|-----|
| `src/platform/posix/vfs` | Files and sockets in the working directory | Containers that can be in different processes. Linux uses it |
| `messages_memory.c` and `stream_memory.c` in `src/vfs/drivers` | In the memory of the program | Containers that are all threads of one program. NuttX and Zephyr use it |

## Logging system

Logging API is inspired by Zephyr's logging API. This requires the following macros to be defined and used by every module that uses logging:

- `LOG_MODULE_REGISTER(module, ...)`: should register the module with the logging system
- `LOG_MODULE_DECLARE(module, ...)`: should declare the module with the logging system

In Zephyr, these two macros are different. Ocre only expects that each source file uses one of them exactly once. It defines the name of the module, which is a part of each message.

Also, the following macros or functions should be defined:

- `LOG_ERR(fmt, ...)`: should log an error message
- `LOG_WRN(fmt, ...)`: should log a warning message
- `LOG_INF(fmt, ...)`: should log an informational message
- `LOG_DBG(fmt, ...)`: should log a debug message

These functions are expected to behave like `printf(3)`.

Check Zephyr's [Logging](https://docs.zephyrproject.org/latest/services/logging/index.html) documentation for more information.

## config.h

Each platform has this file, `ocre/platform/config.h`. It must define, or include a file that defines, the following macros:

- `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`: the default [working directory](StateInformation.md) of Ocre. It is `src/ocre/var/lib/ocre` in a build for Linux, `/var/lib/ocre` in the packages for Linux, `/data/ocre` on NuttX and `/lfs/ocre` on Zephyr.
- `CONFIG_OCRE_INTERPRETER_STACK_SIZE`: the stack of the interpreter for each thread of a container, in bytes. [The table below](#the-platforms) has the values.

The other options of Ocre, such as `CONFIG_OCRE_FILESYSTEM`, are defined here as well, or come from the configuration of the system: `nuttx/config.h` on NuttX, and `autoconf.h` on Zephyr.

## The platforms

Ocre has three platforms. This table has what each one does for the parts above:

| | Linux | NuttX | Zephyr |
|---|-------|-------|--------|
| Code | `src/platform/posix` | `src/platform/nuttx`, and most of `src/platform/posix` | `src/platform/zephyr` |
| POSIX API | With `-pthread`, which the build selects | A part of the system | `CONFIG_POSIX_API`, which `CONFIG_OCRE` enables |
| Container loading | `mmap(2)`, in `file_mmap.c` | `open(2)`, `malloc(3)` and `read(2)`, in `file_alloc_read.c` | The same as on NuttX |
| Space for an image | `fallocate(2)`, if the file system can do it | `fallocate(2)`, which does not reserve anything yet | Not reserved. There is no function for this |
| User memory | `malloc(3)`, `realloc(3)` and `free(3)` | `malloc(3)`, `realloc(3)` and `free(3)` | `aligned_alloc(3)`, `realloc(3)` and `free(3)`, or the [shared multi heap](#zephyr) |
| Random numbers | `getrandom(2)` | `getrandom(2)`. Check [below](#nuttx) | `sys_rand_get()` |
| Random numbers for keys | `getrandom(2)` with `GRND_NONBLOCK` | `getrandom(2)`, if the [options](../building/application/NuttxConfiguration.md#random-numbers) have a good source | `sys_csrand_get()`, if there is [hardware](../building/application/ZephyrConfiguration.md#random-numbers) for it |
| Lock of the working directory | `flock(2)`, on the file `.lock` in it | `flock(2)`, which needs `CONFIG_FS_LOCK_BUCKET_SIZE` | A list in memory |
| Stack of each container | `CONFIG_OCRE_CONTAINER_STACK_SIZE`: 256 KB | `CONFIG_OCRE_CONTAINER_STACK_SIZE`: 8 KB, and 64 KB in the simulator | `CONFIG_DYNAMIC_THREAD_STACK_SIZE`. Check [stacks](../building/application/ZephyrConfiguration.md#stacks) |
| Stack of the interpreter, for each thread of a container | `CONFIG_OCRE_INTERPRETER_STACK_SIZE`: 64 KB | The same option: 8 KB by default | The same option: 8 KB by default |
| Threads that the containers create | Allocated by the system | Allocated by the system | A fixed number, in `container_threads.c`. Check [threads](../building/application/ZephyrConfiguration.md#threads) |
| Logs of the containers | In files | In RAM, with `stream.c` | In RAM, with `stream.c` |
| Encryption for the [remote control](../using/RemoteControl.md) | OpenSSL, in `posix/tls.c` | Mbed TLS, in `common/tls_mbedtls.c` | The same as on NuttX |
| [Signatures](../using/SignedImages.md) of the images | OpenSSL, in `posix/ecdsa.c` | Mbed TLS, in `nuttx/ecdsa.c`, if the options are on | The PSA functions of Mbed TLS, in `zephyr/ecdsa.c`, if the options are on |
| Download of the images | libcurl | The web client of the NuttX applications, with `CONFIG_NETUTILS_WEBCLIENT` | The HTTP client of Zephyr, with `CONFIG_OCRE_DOWNLOAD` |
| Messages of Ocre | `fprintf(3)` to `stderr` | `fprintf(3)` to `stderr` | The logging system of Zephyr |
| `config.h` | Defines the options | Includes `nuttx/config.h` | Empty. Zephyr gives its `autoconf.h` to every file |

The runtime engine has its own code for each of these systems, which is not a part of Ocre.

### Linux

This platform is for POSIX systems. Other ones than Linux may not need `-pthread`.

**Stack of the containers.** The runtime engine writes to the whole stack of each thread that runs a container, to be sure that it is available. So all of it is really used, and it matters that it is not larger than needed: with the usual default of 8 MB, each container would use 8 MB more. `CONFIG_OCRE_CONTAINER_STACK_SIZE`, in `config.h`, sets the size of these stacks. It is 256 KB, and 4 more pages that cannot be used because they detect when the stack is full. The comment there tells how much was measured. The threads that a container creates have the same size, from `cmake/wamr.cmake`. If it is not defined, the containers have the default size of the system.

The calls inside of an interpreted container do not use this stack, but the operand stack of the runtime engine. `CONFIG_OCRE_INTERPRETER_STACK_SIZE` sets its size, which is 64 KB. The ones of a container compiled ahead of time do. In both cases, a container with too many nested calls is aborted, and its exit status is not zero.

**Container loading.** `mmap(2)` is the recommended way, because the image can then be used where it is, without a copy. If a system does not have it, there are two other implementations: `file_alloc_read.c`, with the functions of POSIX, and `file_alloc_fread.c`, with file streams.

**Messages of Ocre.** `LOG_MODULE_REGISTER(module, ...)` and `LOG_MODULE_DECLARE(module, ...)` only define a `static const` variable with the name of the module. `CONFIG_OCRE_LOG_LEVEL` chooses the messages that are in the build, and `CONFIG_OCRE_LOG_LEVEL_DEFAULT` the ones that are shown.

**Options.** `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` is `src/ocre/var/lib/ocre`, or `/var/lib/ocre` for the [packages](../using/Packages.md). There, the daemonless program uses a directory of the user instead. The memory that the features need does not matter on Linux, so everything that works on Linux is enabled.

### NuttX

[Apache NuttX](https://nuttx.apache.org) is close to POSIX, so most of the files are the ones of the Linux platform. For the options of an application, check [Configuration for NuttX](../building/application/NuttxConfiguration.md).

Only the flat build of NuttX is supported (`CONFIG_BUILD_FLAT`), where the applications and the system are one program. There, all the programs have the same variables, but each one has its own threads and file descriptors. This has consequences:

- Only one program can use the Ocre Library at a time.
- The containers are threads of the program that started them. When it exits, they end too, and their memory is not released. So call `ocre_deinitialize()` before. If a program ends without it, for example because of Ctrl-C, the next one can still use Ocre, but this memory is lost until the device starts again.
- There is no `fork()`, so the [daemon](../using/modes/daemon.md) and [daemonless](../using/modes/daemonless.md) programs for Linux, which start a process for each container, do not work. NuttX has [its own `ocred`](../using/modes/monolithic.md#on-nuttx), where the containers are threads.

**Runtime engine.** Ocre builds the version of its own submodule, with the options that the containers need. The package of the NuttX applications for the same runtime engine (`CONFIG_INTERPRETERS_WAMR`) has other options, and cannot be used at the same time.

The runtime engine stops a container that is blocked with the signal `SIGUSR1`. It installs the handler only once after the boot, but NuttX removes it when the program exits. `blocking_op.c` installs it each time that Ocre is initialized, also if the last program ended without `ocre_deinitialize()`. Without it, the next program could not stop its containers.

**Stack of the containers.** The simulator needs 64 KB, because the system also uses this stack for the functions of the computer. A container that waits to start again because of its [restart policy](../using/cli/ocre.md#ocre-container-create) keeps its stack, and uses the same one for the next run.

**User memory.** If the board has external RAM, NuttX can add it to the heap. Check [Adding a NuttX board](../building/boards/AddNuttxBoard.md#memory).

**Random numbers.** `getrandom(2)` reads `/dev/urandom`. If NuttX has a driver for the hardware generator of the chip, the numbers come from it. **Otherwise, they are the same after each boot,** also for the containers, so do not use them for keys. The simulator has no generator. QEMU has one, with a [device](../building/boards/nuttx/qemu.md#start).

**Logs of the containers.** `stream.c` makes the file descriptor that the container writes to, in the same way as NuttX does for `eventfd()`. `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of the log. With 0, there are no logs, and the containers write directly to the console.

**Download of the images.** With `CONFIG_OCRE_DOWNLOAD_HTTPS`, `ocre_context_download_image()` also supports [https](../building/application/NuttxConfiguration.md#downloads-with-https), with Mbed TLS. The name of the host, the path, and each line of the answer have a maximum length: check `CONFIG_WEBCLIENT_MAXHOSTNAME`, `CONFIG_WEBCLIENT_MAXFILENAME` and `CONFIG_WEBCLIENT_MAXHTTPLINE`. Their defaults are small, so set them if your server redirects to another one.

**Virtual files.** The driver [`gpio`](../using/vfs/drivers/gpio.md) uses the pins that the board registers as devices in `/dev` (`gpio.c`).

**Options.** They are in the `Kconfig` file of the `system/ocre` application. [Building for NuttX](../building/Nuttx.md#kconfig) has more about it.

### Zephyr

For the options of an application, check [Configuration for Zephyr](../building/application/ZephyrConfiguration.md).

**Container loading.** Zephyr does not support `mmap(2)` for files, so the program is read into the memory.

**User memory.** If `CONFIG_SHARED_MULTI_HEAP` is enabled, the functions are `shared_multi_heap_aligned_alloc()` with `SMH_REG_ATTR_EXTERNAL`, and `shared_multi_heap_free()`. In this case, `ocre_platform_realloc()` is `shared_multi_heap_realloc()`. Check the [Shared Multi Heap](https://docs.zephyrproject.org/latest/kernel/memory_management/shared_multi_heap.html) documentation of Zephyr, or [Adding a Zephyr board](../building/boards/AddZephyrBoard.md).

**Threads that the containers create.** The runtime engine does not allocate them on Zephyr. `container_threads.c` gives it the memory for them when Zephyr starts, and waits until they have ended before the runtime engine is destroyed.

**Logs of the containers.** They work as on NuttX: `stream.c` makes the file descriptor, and `CONFIG_OCRE_CONTAINER_LOG_SIZE` is the size of the log.

**Input of the containers.** A shell of Zephyr is not a file, and only the thread that waits for the container can read its keys. So this thread gives them to the container through a pipe in `local.c`, and looks for Ctrl-C. This pipe has 1024 bytes, so that Ctrl-C and the keys to leave do not stay in the shell behind a text that the container has not read yet. The memory for it is only there while a container with an input runs. `ocre_platform_local_is_wanted()` tells if the container has tried to read from it yet, or has waited for something to read. If not, the keys stay in the shell for the first second of the program, because they can be the next command.

**Download of the images.** With `CONFIG_OCRE_DOWNLOAD_HTTPS`, `ocre_context_download_image()` also supports [https](../building/application/ZephyrConfiguration.md#downloads-with-https), with Mbed TLS.

**Working directory.** Zephyr has no locks for files. There is only one program, so `lock.c` keeps a list of the directories that are in use. It compares them without `.`, `..` and repeated `/`: Zephyr has no links and no current directory, so this finds a directory under any of its names. Only on FAT, a name with other capital letters is not found.

**Options.** They are in `zephyr/Kconfig`. [Building for Zephyr](../building/Zephyr.md#kconfig) has more about it.

## Options of NuttX and Zephyr

Each of them has its own file with the options, because they depend on other options of the system and enable others. But an option that is in both files is the same for the user: the type, the title, the default, the range and the help text. The same is for what it does.

So if you add or change one, do it in both files. In the help text, a paragraph that is only for one system begins with "On NuttX, " or "On Zephyr, ":

```text
Each of them needs a thread, but only until the address is known.

On NuttX, the stack of this thread has PTHREAD_STACK_DEFAULT bytes.
```

This test compares the files, and CI runs it too:

```sh
python3 tests/kconfig/test_kconfig.py
```

It also fails if only one of the systems has an option. If there is a good reason for a difference, add it to the lists at the beginning of the test. It is not a reason that nobody has done it for the other system yet.

Each option also needs a help text, and the code has to use it. The test does not compare what an option depends on and what it enables, because this is different in each system. So check it yourself.

On Linux, the options are in `src/platform/posix/include/ocre/platform/config.h`. They are not for the user, so the test does not look at them.
