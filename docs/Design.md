<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Design

Ocre is provided as a library to be included in other applications.

Some applications are provided as examples or templates. Please refer to each application's documentation for more information.

## Components

The Ocre library is divided into several components:

- **Ocre Common**: common code reused across Ocre components
- **Ocre Platform**: platform-specific code
  - Zephyr: platform-specific code for Zephyr systems
  - POSIX: platform-specific code for POSIX systems like Linux
- **Ocre Core**: the main Ocre library
  - Ocre Library (`ocre/library.h`): initialization and context lifecycle
  - Ocre Context (`ocre/context.h`): container management within a working directory
  - Ocre Container (`ocre/container.h`): individual container lifecycle
- **Ocre Shell**: the command-line interface for Ocre
- **Ocre Runtime**: the runtime engine interface (`ocre/runtime/vtable.h`) and built-in WAMR/WASI-P1 engine

These components and their relationships are described below:

```mermaid
classDiagram
    class OcrePlatform {
        <<interface>>
        +ocre_platform_load_file(path, size) void*
        +ocre_platform_unload_file(buffer, size) int
        +ocre_platform_lstat(path, buf) int
        +ocre_platform_random(buffer, size) int
        +ocre_platform_malloc(size) void*
        +ocre_platform_free(p) void
        +ocre_platform_realloc(p, size) void*
        +LOG_ERR(fmt)
        +LOG_WRN(fmt)
        +LOG_INF(fmt)
        +LOG_DBG(fmt)
    }

    class OcreRuntimeVtable {
        <<interface>>
        +runtime_name string
        +init() int
        +deinit() int
        +create(id, img_path, workdir, ...) void*
        +destroy(ctx) int
        +thread_execute(ctx, sem) int
        +stop(ctx) int
        +kill(ctx) int
        +pause(ctx) int
        +unpause(ctx) int
    }

    class WamrWasip1 {
        +runtime_name = "wamr/wasip1"
    }

    class OcreLibrary {
        +ocre_initialize(vtable[]) int
        +ocre_create_context(workdir) ocre_context*
        +ocre_destroy_context(context) int
        +ocre_deinitialize() void
    }

    class OcreContext {
        -working_directory string
        -containers container_node*
        -mutex pthread_mutex_t
        +ocre_context_create_container(...) ocre_container*
        +ocre_context_get_container_by_id(id) ocre_container*
        +ocre_context_remove_container(container) int
        +ocre_context_get_containers(out, max) int
        +ocre_context_get_container_count() int
        +ocre_context_get_working_directory() string
    }

    class OcreContainer {
        -status ocre_container_status_t
        -detached bool
        -runtime ocre_runtime_vtable*
        -thread pthread_t
        +ocre_container_start() int
        +ocre_container_stop() int
        +ocre_container_kill() int
        +ocre_container_pause() int
        +ocre_container_unpause() int
        +ocre_container_wait(status) int
        +ocre_container_get_status() ocre_container_status_t
        +ocre_container_get_id() string
        +ocre_container_get_image() string
        +ocre_container_is_detached() bool
    }

    class OcreContainerArgs {
        +argv string[]
        +envp string[]
        +capabilities string[]
        +mounts string[]
    }

    class OcreShell {
        +container create/run/start/kill/wait/ps/rm
        +image ls/pull/rm
    }

    OcreLibrary --> OcrePlatform : uses
    OcreLibrary --> OcreRuntimeVtable : registers and manages
    OcreLibrary "1" --> "0..*" OcreContext : creates/destroys
    OcreContext "1" --> "0..*" OcreContainer : owns
    OcreContainer --> OcreRuntimeVtable : runs via vtable
    OcreContainer --> OcreContainerArgs : configured by
    WamrWasip1 ..|> OcreRuntimeVtable : implements
    OcreShell --> OcreLibrary : drives
```

### Ocre Common

The Ocre Common component provides common code reused across Ocre components, including version information (`version.h`) and commit ID (`commit_id.h`).

### Ocre Platform

The Ocre Platform component provides platform-specific implementations for POSIX and Zephyr, exposing a common interface to Ocre. It abstracts platform-specific functionality including binary file loading/mapping, memory allocation, logging, and configuration.

The platform must provide:

- **File I/O**: `ocre_platform_load_file` / `ocre_platform_unload_file` — load a binary image into memory (e.g. via `mmap` on POSIX, or `read` on Zephyr)
- **Memory**: `ocre_platform_malloc` / `ocre_platform_free` / `ocre_platform_realloc` — application-level memory (supports tiered memory on Zephyr via `shared_multi_heap`)
- **Logging**: `LOG_ERR` / `LOG_WRN` / `LOG_INF` / `LOG_DBG` macros (Zephyr-style logging API)
- **Config**: `config.h` defining `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` and other Kconfig-style options
- **lstat**: `ocre_platform_lstat` — file metadata query
- **Random numbers**: `ocre_platform_random` — for the names of the containers

Check the [Ocre Platform](Platform.md), [Ocre Zephyr Platform](PlatformZephyr.md) and [Ocre POSIX Platform](PlatformPosix.md) documentation for more details.

### Ocre Core

The Ocre Core component is the main Ocre library. The public API is exposed through `<ocre/ocre.h>`, which aggregates:

- `<ocre/library.h>` — library init/deinit and context lifecycle
- `<ocre/context.h>` — container management within a context
- `<ocre/container.h>` — container lifecycle and inspection

#### Library

`ocre_initialize()` registers runtime engines (always includes the built-in WAMR/WASI-P1 engine, plus any user-supplied vtables), initializes them, and prepares global state. It must be called once before any other Ocre API.

`ocre_create_context()` creates a new context bound to a working directory (default: `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY`). Each working directory may only be used by one context at a time. The library ensures the `images/` and `containers/` subdirectories exist on creation.

`ocre_deinitialize()` destroys all contexts and deinitializes all registered runtime engines.

#### Context

An Ocre context (`ocre_context`) manages a collection of containers within a working directory. The working directory has the following structure:

```
<workdir>/
├── images/       # WASM image files available for execution
└── containers/
    └── <id>/
        └── rootfs/   # Per-container persistent storage (when "filesystem" capability is enabled)
```

Whenever a context is destroyed, all running containers are killed, all containers are waited on, and then all containers are removed. See [State Information](StateInformation.md) for more details.

#### Container

An Ocre container (`ocre_container`) runs an image on a runtime engine, isolated from the others. It is not a process of the operating system: each container is a thread of the application that uses the library. The [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs on Linux start one process for each container, and use the library there. Containers are created with a reference to an image file (looked up under `<workdir>/images/`), a runtime engine name, an optional ID, optional arguments (`ocre_container_args`), and optional I/O file descriptors.

`ocre_container_args` carries:

- `argv` — command-line arguments passed to the container entry point
- `envp` — environment variables (in `VAR=value` form)
- `capabilities` — feature flags (e.g. `"filesystem"`, `"networking"`, `"ocre:api"`)
- `mounts` — virtual mount points in `source:destination` form

An Ocre container can be in one of the following states:

- **Created**: The container has been created but not yet started.
- **Running**: The container is currently running and executing.
- **Paused**: The container has been paused and is not running.
- **Exited**: The container has exited but the exit status has not been collected yet (transient; resolved by `ocre_container_wait()`).
- **Stopped**: The container has been stopped and the exit status has been collected.
- **Error**: The container could not be started because of an internal error, for example if its thread could not be created. An error in the code of the container does not lead to this state, but to **Exited**, and its exit status is `OCRE_SIGNAL_ABORT`.

`ocre_container_stop()` asks the container to end, and `ocre_container_kill()` ends it immediately. The first one returns before the container has ended, and it is possible that it never does, so wait for some time and then kill it.

The runtime engine may not support all the operations. The built-in one does not support `ocre_container_pause()` and `ocre_container_unpause()`, which always fail.

The exit status given by `ocre_container_wait()` tells how the container ended. It has the same format as the one of `waitpid()`, and it is read with similar macros, which are available on all the platforms:

```c
int status;

if (ocre_container_wait(container, &status) == 0) {
    if (OCRE_WIFEXITED(status)) {
        /* It ended by itself */
        printf("exit code %d\n", OCRE_WEXITSTATUS(status));
    } else if (OCRE_WIFSIGNALED(status)) {
        /* OCRE_SIGNAL_KILL if it was killed, OCRE_SIGNAL_TERM if it was stopped, and OCRE_SIGNAL_ABORT if it was
         * aborted by an error */
        printf("terminated by signal %d\n", OCRE_WTERMSIG(status));
    }
}
```

As in POSIX, only the lowest 8 bits of the exit code are kept. A container that could not be executed exits with code 127 (`OCRE_EXIT_CODE_NOT_EXECUTED`).

```mermaid
stateDiagram-v2
    [*] --> Created : ocre_context_create_container()
    Created --> Running : ocre_container_start()
    Running --> Paused : ocre_container_pause()
    Paused --> Running : ocre_container_unpause()
    Running --> Exited : natural exit or runtime error
    Running --> Exited : ocre_container_kill()
    Running --> Exited : ocre_container_stop()
    Exited --> Stopped : ocre_container_wait()
    Created --> Error : failed to start
    Stopped --> Error : failed to start
    Created --> [*] : ocre_context_remove_container()
    Stopped --> Running : ocre_container_start()
    Stopped --> [*] : ocre_context_remove_container()
    Error --> [*] : ocre_context_remove_container()
```

### Ocre Shell

The Ocre Shell component provides the command-line interface for Ocre. It allows the user to interact with Ocre containers through a simple command-line interface familiar to Docker users.

It is used by the [firmware sample](samples/firmware.md) on Zephyr, and by the [daemon](programs/daemon.md) and [daemonless](programs/daemonless.md) programs on Linux.

Refer to the [Ocre Shell](OcreCli.md) documentation for more details.

### Ocre Runtime

The Ocre Runtime component defines the `ocre_runtime_vtable` interface (`<ocre/runtime/vtable.h>`), which is the plugin contract for custom runtime engines. The vtable includes function pointers for `init`, `deinit`, `create`, `destroy`, `thread_execute`, `stop`, `kill`, `pause`, and `unpause`.

The built-in runtime engine is **WAMR/WASI-P1** (`wamr/wasip1`), which uses the WebAssembly Micro-Runtime to execute WASM modules compiled against the WASI Preview 1 ABI. Additional runtime engines can be registered at initialization time via `ocre_initialize()`. Check [Custom runtime engine](CustomRuntime.md) to write one.
