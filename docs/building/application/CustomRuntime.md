<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Custom runtime engine

A runtime engine is the part of Ocre that executes the programs of the containers. The built-in one is `wamr/wasip1`, which executes WebAssembly. This page is for developers of an application that uses the Ocre Library. It explains how to add another runtime engine to it.

## When you need this

You need it to run something that `wamr/wasip1` cannot run, for example scripts, or WebAssembly with another engine. Your containers then have the same API, life cycle and working directory as the other ones, and both types can run at the same time.

You do not need it to give files, the network or shared memory to a WebAssembly container. Check [Writing containers](../../containers/WritingContainers.md) for what it can already use.

It only works in your own application, with the [Ocre Library](OcreLibrary.md). [Daemonless](../../using/modes/daemonless.md) and the [daemon](../../using/modes/daemon.md) on Linux, and [`ocred`](../../using/modes/monolithic.md#on-nuttx) on NuttX, always use `wamr/wasip1`, and there is no option to load another one.

## The sample

The sample in `src/samples/custom-runtime` is a complete runtime engine, in a little more than 200 lines. Its programs are text files with one command per line, and each one is in an [image](#the-image):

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
hello: exit code 3
Sleeping...
forever: terminated by signal 9
```

## Register and select it

A runtime engine is a `struct ocre_runtime_vtable`, from `<ocre/runtime/vtable.h>`. Give a list of them to `ocre_initialize()`, with `NULL` at the end. Then use the name when you create a container:

```c
const struct ocre_runtime_vtable *const runtimes[] = {&ocre_sample_script_vtable, NULL};

ocre_initialize(runtimes);

struct ocre_context *context = ocre_create_context(NULL, NULL);

const struct ocre_container_args arguments = {.runtime = "sample/script"};

struct ocre_container *container = ocre_context_create_container(context, "hello", NULL, true, &arguments, NULL);
```

- `wamr/wasip1` is always registered too, and it is the first one.
- If the name of the runtime engine is `NULL`, Ocre [chooses one for the image](../../containers/ImageFormat.md#the-runtime-engine): the one that the image names, or the first one that runs its platform. For this, an engine has the member [`platforms`](#platforms).
- If you give the name, or the image has it, Ocre does not check the platform and the content of the program. The engine decides if it can run it.
- The container keeps its engine. Another order in a later version of your application only changes the new containers.
- The array can be temporary, but each `struct ocre_runtime_vtable` must be valid until `ocre_deinitialize()` returns. Ocre keeps a pointer to it.

The option `-r` of the `ocre` [command line](../../using/cli/ocre.md) also selects the runtime engine. This only makes sense in the [monolithic mode](../../using/modes/monolithic.md) on Zephyr, where your application runs the containers of the command.

### Names

The name can be any string. If two runtime engines have the same name, `ocre_initialize()` fails. These are taken:

| Name | Runtime engine |
|------|---------|
| `wamr/wasip1` | The built-in one |
| `sample/script` | The sample |

Use the name of your engine or of your company as the first part, such as `mycompany/engine`.

### Platforms

These two members of `struct ocre_runtime_vtable` say what the engine can run. Both are optional:

| Member | Meaning |
|--------|---------|
| `platforms` | The [platforms](../../containers/ImageFormat.md#platform) of the images that it runs, the best one first, and `NULL` at the end. If it is `NULL`, Ocre never chooses this engine by itself: it needs its name |
| `aot` | The format of the compiled programs that it runs, such as `wamr-6`. It is compared with the label [`org.project-ocre.aot`](../../containers/ImageFormat.md#aot). If it is `NULL`, it runs none |

For example, for a second engine for WebAssembly:

```c
static const char *const platforms[] = {"wasip1/wasm/lime1", "wasip1/wasm", NULL};
```

With `wasip1/wasm`, the engine runs every module for WASI preview 1. If there are several such engines, the first one that was registered wins, and this is `wamr/wasip1`. So the user, or the image, has to give the name of the other one.

## The image

The program is in an [OCI image](../../containers/ImageFormat.md), as for the built-in engine. It does not have to be WebAssembly, so give it a platform of your own, and the name of the engine. `ocre-image` only takes WebAssembly, so use a [Containerfile](../../containers/BuildingImages.md#with-a-containerfile). This is the one for a script of the sample:

```dockerfile
FROM scratch
COPY hello.script /
ENTRYPOINT ["/hello.script"]
LABEL org.project-ocre.runtime="sample/script"
```

```sh
docker buildx build -f Containerfile --platform sample/script --provenance=false \
    --output type=oci,dest=hello.tar,compression=uncompressed .
```

Load the file `hello.tar` in your application with [`ocre_context_load_image()`](OcreLibrary.md#images), after `ocre_initialize()` with your engine. `main.c` of the sample shows how.

The label with the name of the engine is why `-r` is not necessary to run it. An Ocre without this engine, such as the `ocre` command on Linux, refuses to load the image, because it does not know its platform.

Ocre reads the image, checks its digest, and gives the engine the place of the program:

- It is a part of a larger file, because the layer stays a tar file. It begins at the byte `img_offset` of the file `img_path`, and has `img_size` bytes. The offset is a multiple of 512.
- The file does not change while the container exists. Open it only for reading.
- If the image has [other files](../../containers/ImageFormat.md#files-of-an-image), they are in the list [`devices`](#files-and-directories), with the driver `image`. Only the built-in engine can read them, and nobody warns the user. So an engine that refuses the devices that it does not know, as the one of the sample, cannot run such an image. On NuttX and Zephyr without `CONFIG_OCRE_VFS`, they are not in the list, and whoever creates the container gets a warning. The copy in a volume works with every engine.
- Ocre only checks the first bytes of the program for its own platforms. Yours can have any content, so do not trust it.

If the program is not valid, `create()` must fail, and [tell the user](#tell-the-user-what-is-wrong) why.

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
| `img_path` | Path of the file with the [program](#the-image). If the working directory is relative, as the default one on Linux, this is relative too | No |
| `img_offset` | Where the program begins in this file, in bytes | It can be 0 |
| `img_size` | Size of the program in bytes, or 0 for everything after `img_offset` | It can be 0 |
| `image` | Name of the image, for messages | Yes |
| `program` | The path of the program in the image, such as `/hello.wasm`, for `argv[0]` | Yes |
| `context_workdir` | [Working directory of the context](#the-context). If you do not need it, ignore it | No |
| `capabilities` | [What the container is allowed to use](#capabilities) | Yes |
| `argv` | Arguments, without the name of the program. The default ones of the image, if the user gave none | Yes |
| `envp` | Environment variables, as `NAME=value`, with the ones of the image | Yes |
| `devices` | [Files and directories](#files-and-directories) for the container | Yes |
| `image_files`, `check_files`, `check_files_arg` | Only for the built-in runtime engine. [Ignore them](#files-and-directories) | Yes |
| `shared_heap`, `shared_heap_size` | [Memory](#shared-heap) in common with other containers | Yes, and the size is then 0 |
| `error` | [Why it failed](#tell-the-user-what-is-wrong) | Yes |
| `stdout_fd`, `stderr_fd` | File descriptors for the output. The one for the input is an argument of [`thread_execute()`](#run-a-container) | Never negative |

The lists end with `NULL`. A list can also be there, but be empty.

Ocre sets all the members. If you call the `create()` of another runtime engine yourself, only `img_path` and `img_size` must be there. For the other members, zero is a good default: no list, no memory, and the standard streams of the program. A later version of Ocre can add members, and zero then means the same as before.

**Most of these pointers are only valid until `create()` returns**, and so is the structure. Copy what you need later:

| Valid until | Members |
|-------------|---------|
| `create()` returns | The structure, `container_id`, `img_path`, `image`, `context_workdir`, `capabilities`, `devices`, `check_files`, `check_files_arg`, `error` |
| `destroy()` returns | `program`, `argv`, `envp`, `shared_heap` |

### Tell the user what is wrong

If `create()` fails, set the reason with `ocre_error_set()` before it returns `NULL`. The application gets it from `ocre_context_create_container()`, and the `ocre` command prints it:

```c
FILE *script = fopen(args->img_path, "r");

if (!script) {
	ocre_error_set(args->error, OCRE_ERROR_FAILED, "Cannot open the script: %s", strerror(errno));
	return NULL;
}

fseek(script, args->img_offset, SEEK_SET);
```

- The format is the one of `printf()`. Write one sentence for the user, without a line feed.
- The code is for programs. Use `OCRE_ERROR_FAILED`, except if something that the user named does not exist: this is `OCRE_ERROR_NOT_FOUND`.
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
| Each file or directory at the top of the image, if it has more than the program | `PATH=image,src=NAME`. Only the built-in runtime engine can read them |

- Ocre checks that each path is only there once. It is absolute, without `.`, `..` and repeated `/`.
- In a path and in a value, there is a `\` before each `=`, `,` and `\`.
- Ocre checks that the source of each `bind` exists when the container is created. It does not check it again later, and not for a container that was [kept](../../how-it-works/StateInformation.md#ocre-library) and is loaded again. So the source can be gone when `thread_execute()` runs. Ocre does not check if the VFS driver exists.

The images for your engine can have [needs](../../containers/ImageFormat.md#needs) too. Ocre checks if the option or the mount is there. An automatic mount is also in this list, for example `/dev/tick=timer`. If a driver serves the right protocol is only checked by an engine that uses the drivers of Ocre, with `check_files`.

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
