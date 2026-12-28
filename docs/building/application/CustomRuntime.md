<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Custom runtime engine

A runtime engine is the part of Ocre that executes the containers. The built-in one is `wamr/wasip1`, which executes WebAssembly. This page is for developers of an application that uses the Ocre Library. It explains how to add another runtime engine to it.

## When you need this

You need it to run something that `wamr/wasip1` cannot run, for example scripts, or WebAssembly with another engine. Your containers then have the same API, life cycle and working directory as the other ones, and both types can run at the same time.

You do not need it to give files, the network or shared memory to a WebAssembly container. Check [Writing containers](../../containers/WritingContainers.md) for what it can already use.

It only works in your own application, with the [Ocre Library](OcreLibrary.md). [Daemonless](../../using/modes/daemonless.md) and the [daemon](../../using/modes/daemon.md) on Linux, and [`ocred`](../../using/modes/monolithic.md#on-nuttx) on NuttX, always use `wamr/wasip1`, and there is no option to load another one.

## The sample

The sample in `src/samples/custom-runtime` is a complete runtime engine, in a little more than 200 lines. Its images are text files with one command per line:

```text
echo Hello from a script!
sleep 1
exit 3
```

- `script_runtime.c` is the runtime engine.
- `main.c` registers it, and runs two containers. The first one ends by itself, and the second one is killed.

It is only for Linux, and part of the default [build](../Linux.md). Run it from the `build` directory:

```sh
./src/samples/custom-runtime/posix/ocre_custom_runtime
```

Between the messages of Ocre, it prints:

```text
Hello from a script!
hello.script: exit code 3
Sleeping...
forever.script: terminated by signal 9
```

## Register and select it

A runtime engine is a `struct ocre_runtime_vtable`, from `<ocre/runtime/vtable.h>`. Give a list of them to `ocre_initialize()`, with `NULL` at the end. Then use the name when you create a container:

```c
const struct ocre_runtime_vtable *const runtimes[] = {&ocre_sample_script_vtable, NULL};

ocre_initialize(runtimes);

struct ocre_context *context = ocre_create_context(NULL, NULL);

const struct ocre_container_args arguments = {.runtime = "sample/script"};

struct ocre_container *container = ocre_context_create_container(context, "hello.script", NULL, true, &arguments, NULL);
```

- `wamr/wasip1` is always registered too, and it is the first one.
- If the name of the runtime engine is `NULL`, Ocre always uses `wamr/wasip1`. It does not look at the image.
- The array can be temporary, but each `struct ocre_runtime_vtable` must be valid until `ocre_deinitialize()` returns. Ocre keeps a pointer to it.

The option `-r` of the `ocre` [command line](../../using/cli/ocre.md) also selects the runtime engine. This only makes sense in the [monolithic mode](../../using/modes/monolithic.md) on Zephyr, where your application runs the containers of the command.

### Names

The name can be any string. If two runtime engines have the same name, `ocre_initialize()` fails. These are taken:

| Name | Runtime engine |
|------|---------|
| `wamr/wasip1` | The built-in one |
| `sample/script` | The sample |

Use the name of your engine or of your company as the first part, such as `mycompany/engine`.

## The image

Ocre does not open the image. It only makes the path, which is `images/NAME` in the [working directory](../../how-it-works/StateInformation.md), and gives it to the runtime engine. So the format of the file is up to you.

Ocre does not check if the file exists either. If the runtime engine cannot open it, `create()` must fail. Only it knows this, so it also [tells the user](#tell-the-user-what-is-wrong).

The name of the image can only have lowercase letters, digits, `_`, `-` and `.`, and cannot start with `.` or `-`.

## The functions

| Function | Required | What it does |
|----------|----------|--------------|
| `init()` | No | Prepares the engine |
| `deinit()` | No | Frees what `init()` allocated |
| `create()` | Yes | Prepares a container, and returns a pointer that identifies it |
| `destroy()` | Yes | Frees what `create()` allocated |
| `thread_execute()` | Yes | Runs the container until it ends |
| `kill()` | Yes | Ends a container now |
| `stop()` | No | Asks a container to end by itself |
| `pause()` | No | Suspends a container |
| `unpause()` | Only with `pause()` | Continues it |

Set the ones that you do not have to `NULL`. For `stop()`, `pause()` and `unpause()`, the function of the API then fails. **Ocre does not check the required ones: if one is missing, the application crashes when it is needed.**

`create()` returns `NULL` if it fails. `thread_execute()` returns the [exit status](#the-exit-status). The other functions return 0 for success, and anything else for an error. Ocre ignores the result of `destroy()`, and only writes a message if `deinit()` fails.

## Order of the calls

1. `ocre_initialize()` calls `init()` once for each runtime engine. If one fails, it calls `deinit()` for the ones before it, and fails. It does not call `deinit()` for the one that failed, so `init()` must clean up after itself.
2. `ocre_context_create_container()` calls `create()`. If it fails, no other function is called for this container.
3. `ocre_container_start()` creates a thread, which calls `thread_execute()`. While it runs, the API can call `kill()`, `stop()`, `pause()` and `unpause()`.
4. After `thread_execute()` returns, the container can be started again, by the application or because of its restart policy. Then `thread_execute()` is called again with the same pointer: in a new thread if the application starts it, and in the same thread if it is the restart policy. So do not keep anything in the thread from one call to the next. There are never two at the same time for one container.
5. `ocre_context_remove_container()` calls `destroy()`. It is only called if the container was never started, or after `thread_execute()` has returned. A container that removes itself calls it too, from its own thread. The end of the context does the same for all its containers. If one is running, it is killed first.
6. `ocre_deinitialize()` destroys the contexts, and then calls `deinit()`. After this, the application can call `ocre_initialize()` again. If a container is still running, its context is not destroyed, and `deinit()` is not called for any runtime engine.

## Threads

`thread_execute()` has its own thread. The other functions run in the thread of the application that calls the API. So protect what they have in common with `thread_execute()`.

| Function | Can run at the same time as |
|----------|-----------------------------|
| `init()`, `deinit()` | Nothing |
| `create()`, `destroy()` | Everything, for other containers. For containers of different contexts, also another `create()` or `destroy()` |
| `thread_execute()` | Everything, except `destroy()` for the same container |
| `kill()`, `stop()`, `pause()`, `unpause()` | `thread_execute()` for the same container, but not each other. Everything, for other containers |

- **Do not call the API of Ocre from these functions.** Ocre holds a lock of the context in `create()` and `destroy()`, and one of the container in `kill()`, `stop()`, `pause()` and `unpause()`. The call could wait forever.
- For the same reason, `kill()`, `stop()`, `pause()` and `unpause()` must return quickly. Until then, nobody can get the status of the container or wait for it.

The thread of `thread_execute()` has a stack of about 256 KB on Linux, of `CONFIG_OCRE_CONTAINER_STACK_SIZE` on NuttX, and of `CONFIG_DYNAMIC_THREAD_STACK_SIZE` on Zephyr. The `SIGPIPE` signal is blocked in it, and in the threads that it creates. So writing to a closed pipe fails with `EPIPE`, and does not end the application.

## The arguments of create()

`create()` gets a pointer to a `struct ocre_runtime_create_args`, which has these members:

| Member | Meaning | Can be `NULL` |
|--------|---------|---------------|
| `container_id` | Name of the container | No |
| `img_path` | Path of the image. If the working directory is relative, as the default one on Linux, this is relative too | No |
| `context_workdir` | [Working directory of the context](#the-context). If you do not need it, ignore it | No |
| `capabilities` | [What the container is allowed to use](#capabilities) | Yes |
| `argv` | Arguments, without the name of the program | Yes |
| `envp` | Environment variables, as `NAME=value` | Yes |
| `devices` | [Files and directories](#files-and-directories) for the container | Yes |
| `shared_heap`, `shared_heap_size` | [Memory](#shared-heap) in common with other containers | Yes, and the size is then 0 |
| `error` | [Why it failed](#tell-the-user-what-is-wrong) | Yes |
| `stdout_fd`, `stderr_fd` | File descriptors for the output. The one for the input is an argument of [`thread_execute()`](#run-a-container) | Never negative |

The lists end with `NULL`. A list can also be there, but be empty.

Ocre sets all the members. If you call the `create()` of another runtime engine yourself, only `img_path` must be there. For the other members, zero is a good default: no list, no memory, and the standard streams of the program. A later version of Ocre can add members, and zero then means the same as before.

**Most of these pointers are only valid until `create()` returns**, and so is the structure. Copy what you need later:

| Valid until | Members |
|-------------|---------|
| `create()` returns | The structure, `container_id`, `img_path`, `context_workdir`, `capabilities`, `devices`, `error` |
| `destroy()` returns | `argv`, `envp`, `shared_heap` |

### Tell the user what is wrong

If `create()` fails, set the reason with `ocre_error_set()` before it returns `NULL`. The application gets it from `ocre_context_create_container()`, and the `ocre` command prints it:

```c
FILE *script = fopen(args->img_path, "r");

if (!script) {
	const int code = errno == ENOENT ? OCRE_ERROR_NOT_FOUND : OCRE_ERROR_FAILED;

	ocre_error_set(args->error, code, "Cannot open the script: %s", strerror(errno));
	return NULL;
}
```

- The format is the one of `printf()`. Write one sentence for the user, without a line feed.
- The code is for programs. Use `OCRE_ERROR_NOT_FOUND` if there is no such image, and `OCRE_ERROR_FAILED` for everything else.
- `args->error` can be `NULL`, and `ocre_error_set()` accepts this.
- The first reason stays. So the function that finds the problem sets it, and the ones that call it can still set a more general one.
- Do not write the same to the log. Ocre does it, at the level for debugging.

Without a reason, the user only gets `The runtime engine 'NAME' failed to create the container`.

### File descriptors

The file descriptors belong to the application. Ocre neither duplicates nor closes them, and it does not check if they are open. Do not close them. The application must keep them open for as long as the container can use them. This is also true for the input, if the application gives it.

### Capabilities

Capabilities are strings, and Ocre gives all of them to the runtime engine. It only does something by itself for two:

- `filesystem`: it creates a directory for the container, which is then the [device](#files-and-directories) with the path `/`.
- `ocre:shared_heap`: it allocates the memory for `shared_heap`.

On NuttX and Zephyr, this needs `CONFIG_OCRE_FILESYSTEM` and `CONFIG_OCRE_SHARED_HEAP`. The runtime engine must do the rest: give the container access to the directory or to the memory, and to nothing else.

You can define your own capabilities. **If you do not know one, let `create()` fail and [tell the user](#tell-the-user-what-is-wrong).** Ocre does not know which ones exist, so nobody else can tell the user. The built-in runtime engine does not do this: it ignores what it does not know, and the container fails later in a way that is hard to understand.

### Files and directories

Everything that the container can open is in `devices`. Each one is `PATH=DRIVER[,OPTION[=VALUE]]...`, as described in [Mounting](../../using/vfs/Mounting.md):

| From | Device |
|------|--------|
| The capability `filesystem` | `/=bind,src=DIRECTORY`. The directory exists, and belongs to this container only. It is the first one in the list |
| A mount, `SOURCE:PATH` | `PATH=bind,src=SOURCE`. The source is a directory, a file or a device, and an absolute path. If it is a volume, this is its directory |
| A mount, `SOURCE:PATH:ro` | `PATH=bind,src=SOURCE,ro`. The container must not change anything there |
| A virtual file | The same text, only the path can be written in another way |

- Ocre checks that each path is only there once. It is absolute, without `.`, `..` and repeated `/`.
- In a path and in a value, there is a `\` before each `=`, `,` and `\`.
- Ocre checks that the source of each `bind` exists when the container is created. It does not check it again later, and not for a container that was [kept](../../how-it-works/StateInformation.md#ocre-library) and is loaded again. So the source can be gone when `thread_execute()` runs. Ocre does not check if the VFS driver exists.

A custom runtime engine cannot use the VFS drivers of Ocre: the interface for this is not public, because it still follows what the built-in runtime engine needs. So a custom runtime engine has to serve by itself the devices that its containers can have, such as the directories of `bind`.

If your containers cannot have a device, let `create()` fail and [tell the user](#tell-the-user-what-is-wrong).

### The context

`context_workdir` is the working directory of the context, with the images and the files of all its containers. It is there for what connects the containers of a context, and only these:

- All the containers of a context get the same path, and the ones of another context get another one. On Linux, each container can be in its own process, so this is the only thing that they have in common.
- The built-in runtime engine gives it to the drivers [`messages`, `stream` and `pipe`](../../using/vfs/README.md#the-drivers), which connect the containers of a context.
- It can be relative, as the default one on Linux.

**Never give a container access to this directory.** Its own files are in the source of the device with the path `/`.

### Shared heap

This is the same memory for all the containers in the context that have the `ocre:shared_heap` capability. The other ones can use it at the same time, also if they have another runtime engine. Ocre does not synchronize anything.

`shared_heap` is `NULL` if the container does not have this capability, or if the shared heap is not in the build. So check for `NULL` even if the capability is in the list.

## Run a container

`thread_execute()` gets the pointer that `create()` returned, the file descriptor for the standard input, and a semaphore. The input belongs to this execution. The next one can get another file descriptor, so do not keep it, and do not close it.

It must:

1. Clear what is left from the previous execution, if there was one.
2. Get ready to be killed.
3. Post the semaphore with `sem_post()`.
4. Run the container.
5. Return the exit status.

**Post the semaphore exactly once each time, also if there is an error.** `ocre_container_start()` waits for it. If you return without posting it, that function never returns. If you post it twice, the next start does not wait until the container is ready.

If something fails before the container can run, post the semaphore and return `OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0)`. For the application, the start was successful, and the container ended with the exit code 127.

When `thread_execute()` returns, nothing of the container can be running anymore. If you created other threads, wait for them first.

### The exit status

Use the macros of `<ocre/container.h>`. `ocre_container_wait()` gives this value to the application without any change:

| How it ended | Return value |
|--------------|--------------|
| By itself | `OCRE_W_EXITCODE(code, 0)`, with a code from 0 to 255 |
| It could not be executed | `OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0)` |
| An error in the container, such as an invalid instruction | `OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT)` |
| `kill()` | `OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)` |
| `stop()`, and the container cannot clean up | `OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM)` |

Do not return a plain number. For example, 3 or -1 would mean that the container was terminated by a signal.

## End a container

### Kill

`kill()` only asks for the end, and returns. `thread_execute()` must notice it and return soon, whatever the container is doing: a loop, a sleep, or waiting for input. Ocre does not stop the thread by force. **If a container cannot be killed, its context cannot be destroyed:** `ocre_context_stop_containers()` and `ocre_destroy_context()` wait for 5 seconds and fail, and `ocre_deinitialize()` leaves the context and the runtime engines as they are.

Ocre only calls `kill()` after the semaphore was posted, and while the container is running. But the container can also have just ended, and Ocre has not noticed it yet.

The simplest solution is in the sample: a variable, protected by a mutex, tells if the container is running. If it is not, `kill()` does nothing and returns an error, and so does `ocre_container_kill()`. Do not remember the request, because it would kill the container the next time that it starts. If the container has a restart policy, `ocre_container_kill()` then waits for up to 1 second. It succeeds if the container has ended, because it does not start again.

### Stop

`stop()` is for containers that can clean up before they end. It must also only ask, and return. Ocre does not wait for the container and does not kill it later. The application, or the runtime engine, has to do this if the container does not end.

If the container then ends by itself, the exit status is the one that it gives, as for any other end.

`stop()` can be called at the same moments as `kill()`, so also just after the container ended.

### Pause

After `pause()` returns 0, the status of the container is paused. After `unpause()` returns 0, it is running again. If they fail, the status does not change.

A paused container can be killed and stopped. Ocre calls `kill()` or `stop()` first, and then `unpause()`, so that the container ends and does nothing else before. It has possibly ended when `unpause()` is called. This is not an error, so return 0. If `unpause()` fails, `ocre_container_kill()` and `ocre_container_stop()` also fail, the container stays paused, and its context cannot be destroyed.

`pause()` can also be called just after the container ended. `thread_execute()` does not return because of a pause. It can return while the container is paused, and the container then ends as usual.
