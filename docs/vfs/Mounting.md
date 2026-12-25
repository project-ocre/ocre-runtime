<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Mounting virtual files

This page has the rules that are the same for all the [drivers](README.md#the-drivers): how to write the option `-D`, what the container sees, and what the errors mean.

## The option

The option `-D` of `ocre run` and `ocre create` adds one virtual file. Use it again for each one:

```
-D PATH=DRIVER[,OPTION[=VALUE]]...
```

For example, in `-D /dev/tick=timer,every=10s,after=1s`:

| Part | Here | Rules |
|------|------|-------|
| Path in the container | `/dev/tick` | It is absolute. The directories that lead to it do not need to exist. `.`, `..` and repeated `/` are removed |
| Driver | `timer` | One of the [list](README.md#the-drivers), or one that [your application adds](WritingDrivers.md#register-it) |
| Options | `every=10s` and `after=1s` | In any order, each one only once. The page of each driver has them. Some have no value |

A number is decimal, or hexadecimal if it starts with `0x`. The [times of a timer](drivers/timer.md#options) have their own form.

### Special characters

`=` and `,` separate the parts. To use one of them in a path, a name or a value, write a `\` before it. To write a `\`, use two.

The shell also gives a meaning to `\`, to spaces and to some other characters. So put the whole text between single quotes. This is the same in a shell of Linux and in the one of Zephyr. For example, `-D '/a\=b=null'` mounts the path `/a=b`.

In the Zephyr shell, a command can only have `CONFIG_SHELL_CMD_BUFF_SIZE` characters (256 by default) and `CONFIG_SHELL_ARGC_MAX` words (20 by default). With many virtual files, increase them.

## Several virtual files

- If a path is inside of another one, the longest one is used.
- The same path cannot be used twice, also not by a virtual file and a mount. The container is not created.
- The same driver can be used in more than one path, and in more than one container.

## What hides what

A virtual file hides what the container has in the same path, from a mount or from its own root directory:

- The container only sees the virtual file, also when it lists the directory.
- What it writes does not reach the hidden file.
- The hidden file does not change, and is still there for the others.

The directories that lead to a virtual file also exist for the container, even if it has no files at all. Then nothing else can be created in them: this fails with `EROFS`. If they also exist in a mount or in its root directory, it sees both contents together.

Nobody can mount something on `/`.

## What the container can do

What `open()`, `read()`, `write()` and `poll()` do depends on the driver. This is the same for all of them:

| Function | What happens |
|----------|--------------|
| `open()` with `O_CREAT` | The file exists already, so this has no effect. With `O_EXCL`, it fails with `EEXIST` |
| `open()` with `O_DIRECTORY`, or of something below the file | Fails with `ENOTDIR` |
| `open()` of too many files | Fails with `EMFILE`. The maximum for each container is 256 on Linux, and `CONFIG_OCRE_VFS_MAX_FILES` on Zephyr. |
| `read()`, `write()` with a size of 0 | Return 0. The driver does not notice it |
| `readv()`, `writev()` | Like one `read()` or `write()` with all the buffers together, of up to 64 KB |
| `read()` of a file open only for writing, and the opposite | Fails with `EBADF` |
| `pread()`, `pwrite()`, `lseek()` | Only for regular files. For devices, they fail with `ESPIPE` |
| `poll()` | Works with virtual files, usual files, sockets and a time limit together |
| `fcntl()` with `F_SETFL` | Changes `O_NONBLOCK` and `O_APPEND` |
| `fstat()`, `stat()` | Give the type of the file, and its size if it is a regular file. The times are 0 |
| `isatty()` | Always 0 |
| `ftruncate()` | Fails with `EINVAL` |
| `fsync()`, `fdatasync()` | Do nothing, and succeed |
| `unlink()`, `rmdir()`, `rename()` | Fail with `EBUSY`. This is also for the directories that lead to a virtual file |
| `mkdir()`, `symlink()`, and `link()` to this path | Fail with `EEXIST` |
| `link()` from this path | Fails with `EXDEV` |
| `readlink()` | Fails with `EINVAL` |
| `utimensat()`, `futimens()` | Fail with `EPERM` |
| `posix_fallocate()` | Fails with `ENOTSUP` |
| `ioctl()` | Does not reach the driver |

A function that waits can always be interrupted:

- `ocre kill` ends the container immediately.
- With `ocre stop`, the [handler](../WritingContainers.md#stop) runs, and the function then fails with `EINTR`.
- If another thread closes the file, the function fails with `EBADF`.

A symbolic link to a virtual file does not work.

## Errors

If something is wrong, the container is not created:

| Message | Reason |
|---------|--------|
| `Invalid device format: ...: must be PATH=DRIVER[,OPTION[=VALUE]]...` | There is no `=`, or no driver after it |
| `Invalid device format: ...: path must be absolute` | The path does not start with `/` |
| `Failed to create container` | Everything else |

For the last one, the messages of Ocre say more. Without a daemon, they are in the terminal, before this one. With the daemon, they are in the [output of `ocred`](../programs/daemon.md). On Zephyr, they are in the log:

| Message of Ocre | Reason |
|--------------------|--------|
| `There is no driver '...'` | The name is wrong, or the option of the driver is not enabled on Zephyr |
| `The driver '...' does not have the option '...'` | |
| `The option '...' was given twice` | |
| `Invalid value for the option '...': '...'` | It is not a number, or it is too small or too large |
| `There are two devices in '...'` | |
| `Something else is mounted on '...'` | There is a mount with the same path |
| `Only a directory can be mounted on '/'` | |
| `Failed to mount the device '...': rc=...` | It is after the ones above. If it is the only one, the driver has a problem: the number is a negative `errno` value |
| `Failed to initialize the virtual files: rc=12` | On Zephyr, one of the [limits](../ZephyrConfiguration.md#limits) is too small |

## What is kept

The virtual files are a part of the container, like its other options. They are there again each time that it starts, also after a restart of the system. To change them, remove the container and create it again.

Each time that the container starts, its files are open for the first time. For example, a timer starts again from the beginning. What a driver keeps is only lost when the container is removed, or when the process of Ocre ends.

## Security

- The container cannot do more than what the options say, also if its program is malicious. It cannot change the options, and it cannot use another driver.
- Who can create containers can use all the drivers.
- Ocre does not check if two containers use the same thing.
- **Do not use a virtual file to hide a secret** that is in a mounted directory. If the container can write there, it can make a symbolic link that leads to the file below. Mount another directory instead.
