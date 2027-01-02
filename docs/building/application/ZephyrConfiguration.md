<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Configuration for Zephyr

This page is for developers of an application that uses Ocre on Zephyr. It explains how to choose its configuration: which options to enable, how much memory is needed, and what to do if something fails.

To add Ocre to an application, check [Zephyr application](CustomZephyrApplication.md). To support a new board, check [Add a Zephyr board](../boards/AddZephyrBoard.md). [Configuration for NuttX](NuttxConfiguration.md) is the same page for that system: most of the options of Ocre have the same names, but other defaults.

## Start from this

These are the options of the `mini` sample, in `prj.conf`. They are enough to run one simple container:

```text
CONFIG_OCRE=y

# Ocre and the containers need more stack than the default of Zephyr
CONFIG_MAIN_STACK_SIZE=8192
CONFIG_DYNAMIC_THREAD_STACK_SIZE=8192

# Files, and entries for poll()
CONFIG_ZVFS_OPEN_MAX=10
CONFIG_ZVFS_POLL_MAX=11

# The same as cache-size in fstab.overlay
CONFIG_FS_LITTLEFS_CACHE_SIZE=256

CONFIG_LOG=y
CONFIG_LOG_MODE_MINIMAL=y
```

Also add a [storage partition](#storage). Then enable the features that your containers need. For more than one container, increase the [limits](#limits).

If you call the Ocre Library from another thread, and not from `main()`, give the 8 KB of stack to that thread. For the `ocre` command in the Zephyr shell, set `CONFIG_SHELL_STACK_SIZE=8192`.

## Features

By default, containers can only [compute, read the clocks, get random numbers, and use their standard input, output and error](../../containers/WritingContainers.md#capabilities). Everything else is disabled. **If a container asks for a capability that is not enabled here, it is ignored without an error.** The exception is `ocre:shared_heap`: without `CONFIG_OCRE_SHARED_HEAP`, the container is not created.

| Option | What it enables | Capability of the container |
|--------|-----------------|-----------------------------|
| `CONFIG_OCRE_FILESYSTEM` | A root directory for the container | `filesystem` |
| `CONFIG_OCRE_KEEP_CONTAINERS` | The containers are [still there after a restart](ContainerLifetime.md#containers-after-a-restart). It needs `CONFIG_OCRE_FILESYSTEM` | None |
| `CONFIG_OCRE_NETWORKING` | Sockets, with TCP and UDP. It [needs the network of Zephyr](#networking) | `networking` |
| `CONFIG_OCRE_VFS_NET` | The network as [virtual files](../../using/vfs/drivers/net.md), with TCP. It is enabled by default with `CONFIG_OCRE_VFS` and `CONFIG_NET_TCP`. For UDP, it also needs [`CONFIG_OCRE_VFS_NET_UDP`](../../using/vfs/drivers/net.md#udp-on-nuttx-and-zephyr) | `networking` |
| `CONFIG_OCRE_SHARED_HEAP` | Memory that is shared by containers | `ocre:shared_heap` |
| `CONFIG_OCRE_VFS` | [Virtual files](../../using/vfs/README.md#zephyr), with an option for each driver. Without it, a container that needs them is not created | None. Use the option `-D` |
| `CONFIG_OCRE_WAMR_AOT` | Programs compiled to native code. Not for the ESP32-S3 | None |
| `CONFIG_OCRE_SHELL` | The `ocre` command line, for the Zephyr shell. It enables `CONFIG_OCRE_DOWNLOAD` | None |
| `CONFIG_OCRE_DOWNLOAD` | `ocre_context_pull_image()` and `ocre_context_download_image()`, to download images with http. Link the application to `OcrePull` | None |
| `CONFIG_OCRE_DOWNLOAD_HTTPS` | Downloads with [https](#downloads-with-https) | None |
| `CONFIG_OCRE_IMAGE_GZIP` | [Images](#images) that are compressed with gzip. It is enabled by default | None |

[Writing containers](../../containers/WritingContainers.md#capabilities) explains what each capability gives.

### The ocre command

`CONFIG_OCRE_SHELL` does not add the command to the Zephyr shell. [Zephyr application](CustomZephyrApplication.md#the-ocre-command) has the few lines that do it. These options of Zephyr make it work well. The `firmware` sample has the first two:

| Option | Why |
|--------|-----|
| `CONFIG_SHELL_STACK_SIZE` | The command runs in the thread of the shell, and sends requests to the server. We use and test `8192` |
| `CONFIG_SHELL_BACKEND_SERIAL_RX_RING_BUFFER_SIZE` | If a long command arrives at once, for example because you paste it, what does not fit here is lost. For example, `256` |
| `CONFIG_SHELL_CMD_BUFF_SIZE`, `CONFIG_SHELL_ARGC_MAX` | The longest command: 256 characters and 20 words by default |

These are its own options:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_MAX_COMMANDS` | 4 | How many `ocre` commands can run at the same time, from 2 to 32. Each one needs what the table of the [limits](#limits) says |
| `CONFIG_OCRE_START_DELAY` | 5 | How many seconds after the start of the server the containers [start again](../../using/modes/monolithic.md#differences-to-the-daemon). With 0, there is no time to remove a container that resets the device. Only with `CONFIG_OCRE_KEEP_CONTAINERS` |

### Remote control

`CONFIG_OCRE_REMOTE` lets the `ocre` command of a computer [control the containers](../../using/RemoteControl.md#nuttx-and-zephyr) over the network. Our firmware has it. In your own one, it is off by default. It needs `CONFIG_NET_TCP`, and a source of random numbers in the hardware, as the [downloads with https](#downloads-with-https). It enables what it needs of Mbed TLS. In a firmware that already has these downloads, it needs about 14 KB of flash and 2 KB of RAM more, without the clients.

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_REMOTE_KEY_FILE` | `/lfs/ocre.key` | The file with the keys of the clients. If it is not there when the device starts, there is no remote control |
| `CONFIG_OCRE_REMOTE_ADDRESS` | `tcp://0.0.0.0:7376` | Where the firmware listens |
| `CONFIG_OCRE_REMOTE_MAX_CLIENTS` | 2 | How many remote commands can run at the same time, from 1 to 16. They also count for `CONFIG_OCRE_MAX_COMMANDS`. For each one, `CONFIG_ZVFS_POLL_MAX` has to be 6 larger, and there are 2 more for all of them together. It also needs memory for the encryption: `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`, `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` and about 20 KB more |
| `CONFIG_OCRE_REMOTE_WITHOUT_KEY` | `n` | **Everybody who can reach the device controls it.** Only for tests. Then it does not need the encryption |

### SSH

The [shell over the network](../../using/RemoteShell.md#zephyr) uses the SSH server of Zephyr, which is still experimental there. Our firmware has it, and can be built [without it](../samples/firmware.md#shells-of-zephyr).

SSH, a download with https, an image with a [signature](#signatures) and the remote control all use the same crypto library, and they can do this at the same time. For this, `CONFIG_MBEDTLS_THREADING_C` has to be `y`, which is the default in [our version of Zephyr](../../contributing/ChangesInZephyr.md). The release 4.5.1 of Zephyr does not have this option. If you use that release, only use one of them at a time. Otherwise, one of them can fail.

In your own system, SSH needs a network, and these options:

```text
CONFIG_SSH_SERVER=y
# For the commands "net sshd" and "net ssh_key"
CONFIG_NET_SHELL=y
# The key of the server, and one of a user
CONFIG_SSH_MAX_HOST_KEYS=2

# To save the key, in a file system that is still there after a restart
CONFIG_SETTINGS=y
CONFIG_SETTINGS_FILE=y
CONFIG_SETTINGS_FILE_PATH="/lfs/settings"
```

Your application must call `settings_subsys_init()` after the file system is mounted. Otherwise, `net ssh_key save` and `net ssh_key load` fail.

The key is only secure with good [random numbers](#random-numbers), as for https. **The simulator and QEMU have none, so others can predict the key there.** Only use the server for tests there.

This has a cost, which was measured with our firmware. The RAM is always used, also if nobody starts the server:

| | Pico Plus 2 W | ESP32-S3 |
|---|---|---|
| Flash | About 30 KB | About 70 KB |
| Internal RAM | About 27 KB | About 27 KB |
| Time to create the key, which is random | 1 minute, in one test | Between 2 and 5 minutes, in three tests |

These options have a default that is usually right:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_SSH_PORT` | 22 | The port |
| `CONFIG_SHELL_PROMPT_SSH` | `zephyr:~$` and a space | The prompt. Our firmware has `ocre:~$` and a space, as in the console |

### Networking

`CONFIG_OCRE` always enables `CONFIG_NETWORKING`, and then Zephyr also enables IPv6, but not IPv4. For the network in the containers, add:

```text
CONFIG_NET_IPV4=y
CONFIG_OCRE_NETWORKING=y
```

If you do not need IPv6, set `CONFIG_NET_IPV6=n` to save memory. The [functions for sockets](../../containers/WritingContainers.md#functions-for-sockets) only allow IPv4 addresses. So with IPv6 alone, a container can only use the [virtual files](../../using/vfs/drivers/net.md) for the network. If both are missing, the build prints a warning, and the containers have no network.

`CONFIG_OCRE_NETWORKING` does not configure the network interface. The application has to do it, for example with `CONFIG_NET_DHCPV4`. Ocre does not wait for the network either. The `firmware` sample has a complete example, with larger stacks and buffers for the network.

### Images

The code that reads an [image](../../using/Images.md) is always in the firmware. These parts are options:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_IMAGE_MAX_FILES` | 256 | How many [files](../../containers/ImageFormat.md#files-of-an-image) an image can have. Each one needs about 40 bytes and the length of its path, for each container that exists |
| `CONFIG_OCRE_SIGNATURE_P384` | [Not always](#signatures) | [Signatures of images](../../using/SignedImages.md) with keys of the type ECDSA P-384, the usual one |
| `CONFIG_OCRE_SIGNATURE_P521` | [Not always](#signatures) | The same for ECDSA P-521. Without both options, the firmware [accepts every image and stores no signature](../../using/SignedImages.md#trust-a-key) |
| `CONFIG_OCRE_ONLY_SIGNED_IMAGES` | No | Only accept [images that a trusted key has signed](../../using/SignedImages.md#only-run-signed-images). Without a valid key, no image is accepted. This turns on the two options before, if the firmware has [what they need](#signatures). Without both of them, the build fails |
| `CONFIG_OCRE_IMAGE_GZIP` | Yes | Images that are [compressed](../../containers/ImageFormat.md#layers). It needs 4 to 5 KB of flash, and 41 KB of the [C library heap](#memory) while an image is pulled or loaded. Without it, such an image is refused: `Layer 1 is compressed with gzip, and this firmware cannot read it. Build the image with 'compression=uncompressed'` |

While an image is pulled or loaded, Ocre also needs about 14 KB of memory, measured on Linux with an image whose JSON files, the manifest and the config, have less than 1 KB each. Larger ones need more: about twice the size of the manifest, and four times the size of the config. Each one can have up to 64 KB. This does not include the network, https and gzip. All of it is in the [C library heap](#memory), also if there is [external RAM](#external-ram). So this heap needs enough free space, or the image cannot be stored.

### Signatures

Mbed TLS checks the [signatures](../../using/SignedImages.md) of the images. It is in the `mbedtls` and `tf-psa-crypto` modules of Zephyr, which are in the `west.yml` of Ocre. The options `CONFIG_OCRE_SIGNATURE_P384` and `CONFIG_OCRE_SIGNATURE_P521` enable what they need of it. They are on by default if the firmware already has Mbed TLS for [https](#downloads-with-https) or the [remote control](#remote-control), or if `CONFIG_OCRE_ONLY_SIGNED_IMAGES` is on. In the other firmwares, turn on the types that you want.

This is how much flash the signatures need, measured with our firmware for the Pico Plus 2 W:

| Types | Flash |
|-------|-------|
| Both | 14 KB |
| Only P-384 | 7 KB |
| Only P-521 | 14 KB |

It is more in a firmware without [https](#downloads-with-https) and the [remote control](#remote-control), because they use the same parts of Mbed TLS.

They need almost no static RAM. A check needs up to 7 KB of the C library heap, and about 2 KB of the stack. [This is how long it takes](../../using/SignedImages.md#create-a-key-pair).

Each key is in one of the `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT` places for keys while it is used, together with the ones of all the encrypted connections. If none is free, the signature cannot be checked. Then a firmware that [only accepts signed images](../../using/SignedImages.md#only-run-signed-images) refuses the image, with `The signature cannot be checked. Probably there is not enough memory`. The others accept it, as an image without a valid signature.

The check of a signature needs no random numbers. But if the board has no [source of them](#random-numbers) in the hardware, Mbed TLS makes Zephyr use ones that can be predicted, with `CONFIG_TEST_RANDOM_GENERATOR`. Then do not use `sys_csrand_get()` in your application for something that has to stay secret.

To only accept [signed images](../../using/SignedImages.md#only-run-signed-images), enable the option for it, and give the public keys to the build, as absolute paths. They are then a part of the firmware, and the build fails if one of them has a type that is not enabled:

```sh
west build -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- -DCONFIG_OCRE_ONLY_SIGNED_IMAGES=y "-DOCRE_TRUST_FILES=/absolute/path/release.pem"
```

### Downloads with https

By default, the downloads only support http. With `CONFIG_OCRE_DOWNLOAD_HTTPS=y`, they also support https, which almost all the registries need. It needs `CONFIG_OCRE_DOWNLOAD`, which `CONFIG_OCRE_SHELL` enables, and the `mbedtls` and `tf-psa-crypto` modules of Zephyr, which are in the `west.yml` of Ocre.

This has a cost. For the `firmware` sample, it is about:

| Board | Flash | Static RAM |
|-------|-------|------------|
| `b_u585i_iot02a` | 114 KB | 4 KB |
| `pico_plus2/rp2350b/m33_0/w` | 111 KB | 3 KB |
| `esp32s3_devkitc` | 144 KB | 3 KB |

During a download, it also needs between 30 KB and 60 KB of the C library heap, depending on the certificates, and 4.5 KB of the stack of the thread that runs the command (`CONFIG_DYNAMIC_THREAD_STACK_SIZE`). The largest part is a buffer of 16 KB for what the server sends. If you control the server, and it never sends more than a certain size in one TLS record, you can reduce `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`.

The C library heap is in the internal RAM. If there is not enough, a download can fail with the message that the certificate is not trusted. On the ESP32 chips with [external RAM](#external-ram), `CONFIG_OCRE_TLS_EXTERNAL_RAM` puts this memory there, for the whole firmware. It is on by default. The keys of the connections are then in the external RAM too, so somebody who can open the device could read them there.

#### Trusted certificates

The certificate of the server and its name are always verified. Zephyr has no list of certificate authorities, so you have to choose the ones that you trust. Without any, every download with https fails.

Give their files to the build, as absolute paths. Each one is in the PEM or DER format:

```sh
west build -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- "-DOCRE_HTTPS_CA_FILES=/absolute/path/ca.pem;/absolute/path/other.der"
```

They are part of the firmware, so to change them, the firmware has to be updated. Only choose the ones that your servers need, and not a complete list as the one of a Linux distribution: each download reads all of them into RAM, and fails if one of them uses an algorithm that is not enabled.

If a server redirects to another one, you need the authorities of both. Almost all the registries do this. For example, the programs of `ghcr.io` are on `pkg-containers.githubusercontent.com`. If one is missing, the message has the name of the server.

An application can also [add its own certificates](CustomZephyrApplication.md#certificates-for-https) while it runs.

#### Expired certificates

With `CONFIG_MBEDTLS_HAVE_TIME_DATE=y`, a certificate that has expired is refused. For this, the device must set its clock before it downloads something, for example with SNTP. Until then, all the downloads with https fail, because the device believes that it is 1970.

This option is off by default, and in our samples, because the boards do not know the date after a reset. Then a certificate that has expired is **accepted**, and Zephyr shows a warning about this in the build. So if somebody steals the key of an old certificate of your server, it can be used forever.

#### Random numbers

TLS is not secure if the random numbers can be predicted. So the build fails if the devicetree of the board has no [source of random numbers](https://docs.zephyrproject.org/latest/hardware/peripherals/entropy.html) in the hardware, or only the one of `native_sim`, which always gives the same numbers. For `native_sim` and QEMU, there is `CONFIG_OCRE_TLS_TEST_RANDOM`, which allows https without security. It does not exist for the other boards.

The driver [`random`](../../using/vfs/drivers/random.md) needs the same source, except with its option `nowait`. It enables `CONFIG_CSPRNG_NEEDED`, so Zephyr uses the hardware if the devicetree has it. For its tests, there is `CONFIG_OCRE_VFS_RANDOM_TEST`. Never use it in a device.

#### Servers

The server needs TLS 1.3, and a certificate with an RSA key, or with an elliptic curve key of the type P-256 or P-384. For servers that only have TLS 1.2, also enable the algorithms that they use:

```text
CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256=y
CONFIG_MBEDTLS_CIPHERSUITE_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256=y
```

If the application has other TLS connections at the same time, increase `CONFIG_NET_SOCKETS_TLS_MAX_CONTEXTS`. A download needs one. Also increase `CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT`: each connection needs about 5 keys. The default is enough for a download and for all the clients of the [remote control](../../using/RemoteControl.md).

If the network or the server is slow, increase the time to connect: `CONFIG_NET_SOCKETS_CONNECT_TIMEOUT`, which is 3000 ms by default, and `CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT`, 10000 ms, for the TLS handshake of https.

### AOT

Such an image has [no protection](../../containers/WritingContainers.md#aot-images), so only enable this if you trust all your images.

On the ESP32-S3, it is not possible: the code would be in memory that this chip cannot execute.

On Arm boards, AOT images also need changes in the memory protection unit and the floating point unit. There is an [example](../boards/zephyr/b_u585i_iot02a.md#aot) for an Arm Cortex-M33.

### Shared heap

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` | 65536 | Size in bytes |

Our firmware does not have it, unless you [switch it on](../samples/firmware.md#features-that-are-off). It is allocated for each context, when a container needs it. To give the registers of a device to a container, use the driver [`mmio`](../../using/vfs/drivers/mmio.md).

### Threads

A container can create threads, if its image was [built for them](../../containers/WritingContainers.md#limits). The runtime engine does not allocate a thread when a container asks for one, so the threads are a part of the firmware:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_CONTAINER_THREADS` | 4 | How many threads all the containers together can create, from 0 to 64. The thread that each container always has does not count |
| `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE` | 8192 with files, the network or virtual files, otherwise 4096 | The stack of each one, in bytes. At least 4096 |

**Memory.** These threads use static RAM also when no container has threads: for each one, its stack and 184 bytes more on an Arm Cortex-M33. With the defaults, this is 33 KB with files, the network or virtual files, and 17 KB without them. If you need this memory for something else, use fewer threads, but not smaller stacks. With `CONFIG_OCRE_CONTAINER_THREADS=0`, nothing is reserved, and `pthread_create()` fails in the containers. While a thread runs, it also needs memory in the same area as its container, at least `CONFIG_OCRE_INTERPRETER_STACK_SIZE`, 8 KB by default, for its own [stack of the interpreter](../../containers/WritingContainers.md#limits).

**Limits.** One container cannot create more than 4. When all of them are used, `pthread_create()` fails with `EAGAIN`, and the console shows `WAMR Zephyr thread create failed: worker pool exhausted`. A thread can be used again after it has ended, or after its container has ended.

**Stack.** It is used like the [stack of the thread of a container](#stacks). In the same measurement, a thread that only waits for a timer used 2.1 KB, and the runtime engine always keeps 1 KB free, to detect an overflow. To create or rename a file, a thread needs up to 4.6 KB, plus what the interruptions use. So 4096 is only enough for threads that use neither files nor the network. If the processor supports it, as an Arm Cortex-M33 does, set `CONFIG_HW_STACK_PROTECTION=y`, as our firmware does: then an overflow stops the device with a message. Without it, the thread overwrites the memory of something else.

**Priority.** The thread of a container, and the ones that it creates, have the lowest priority for applications, `K_LOWEST_APPLICATION_THREAD_PRIO`. So a container that never waits shares the processor with the other containers, and everything else runs first: the drivers, the network, your application and the server of the `ocre` command. This needs `CONFIG_TIMESLICING`, which Zephyr enables by default. If your application has a thread that never waits, give it the same priority, otherwise the containers never run.

The Zephyr shell also has the lowest priority by default. Then a busy container can stop it: each time that something else runs, Zephyr gives the container a new time slice, so it can take very long until the shell gets one. So give the shell a higher priority, as our firmware does, with `CONFIG_SHELL_THREAD_PRIORITY_OVERRIDE=y` and `CONFIG_SHELL_THREAD_PRIORITY=13`. For the same reason, a thread of your application should not wake up more often than `CONFIG_TIMESLICE_SIZE` (20 ms) all the time, if there can be several busy containers.

### Logs

| Option | Default | Values |
|--------|---------|--------|
| `CONFIG_OCRE_LOG_LEVEL_*` | The default of Zephyr | `OFF`, `ERR`, `WRN`, `INF` or `DBG` |
| `CONFIG_OCRE_WAMR_LOG_LEVEL` | 2 | 0 (fatal) to 4 (verbose), for the runtime engine |

### Logs of the containers

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_CONTAINER_LOG_SIZE` | 4096 with `CONFIG_OCRE_SHELL`, otherwise 0 | How many bytes of the output of each container to keep in RAM |

With this, `ocre logs` and `ocre_container_logs()` show the last output of a container, and `ocre attach` the new one. When the log is full, the oldest output is dropped. Nothing is written to the flash, so the logs are lost when the device restarts.

A detached container then only writes to its log, and not to the console. The other containers write to both. With 0, there are no logs, and all of them write to the console. Then `ocre attach` is not possible, and a container that is not detached cannot read what is typed.

The memory is in the external RAM with `CONFIG_SHARED_MULTI_HEAP`, otherwise in the C library heap. It is allocated when the container starts for the first time, and freed when the container is removed.

## Memory

Three areas of memory are used:

| Area | Used for | How to change its size |
|------|----------|------------------------|
| C library heap (`malloc()`) | Ocre. Also the images, the containers and their logs, if `CONFIG_SHARED_MULTI_HEAP` is not enabled | `CONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE`. With -1, the default for most boards, it is all the RAM that is not used by something else |
| External RAM | The images, the containers and their logs, if `CONFIG_SHARED_MULTI_HEAP=y` | It depends on the board |
| System heap of Zephyr | The stacks of the containers, and of the `ocre` commands | `CONFIG_HEAP_MEM_POOL_SIZE`. Ocre asks for at least 32 KB, or 56 KB with the `ocre` command |

### How much is needed

These numbers were measured with Zephyr 4.5.1 on `mps2/an521/cpu0`, which is an Arm Cortex-M33 in QEMU, without external RAM. The statistics of the heaps were enabled with `CONFIG_SYS_HEAP_RUNTIME_STATS`:

| What | Memory | Area |
|------|--------|------|
| Ocre, with one context and no containers | 1.8 KB | C library heap |
| Each container that was created | About 3 to 4 times the size of the program. For example, 54 KB for a program of 17 KB, and 125 KB for one of 37 KB. `ocre image inspect` shows the size | C library heap |
| Each container that is running, in addition | The memory of the container, plus about 18 KB. 8 KB of this are `CONFIG_OCRE_INTERPRETER_STACK_SIZE` | C library heap |
| Each container that was started, in addition | `CONFIG_OCRE_CONTAINER_LOG_SIZE` | C library heap |
| Each container that is running, in addition | `CONFIG_DYNAMIC_THREAD_STACK_SIZE` | System heap |
| The largest number of `ocre` commands that ran at the same time, for each one | `CONFIG_DYNAMIC_THREAD_STACK_SIZE` | System heap |
| The [threads](#threads) that the containers can create | `CONFIG_OCRE_CONTAINER_THREADS` times `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE` and 184 bytes | Static RAM of the firmware |

A container that waits to start again because of its [restart policy](../../using/cli/ocre.md#ocre-container-create) keeps its stack, but not the rest of what a running container needs. The next run uses the same stack. The stack of the last container that has removed itself (`--rm`) is freed when Ocre is used the next time, for example by any `ocre` command about containers.

The program is in RAM until the container is removed, not only while it runs. If two containers use the same image, it is there twice.

To reduce the memory of a container, check [Writing containers](../../containers/WritingContainers.md#memory).

To these numbers, add the static memory of the firmware. `west build` prints it at its end, and [Flash and memory](../FlashAndMemory.md) has it for our samples. It includes the system heap, the [threads](#threads) that the containers can create, and the network buffers and stacks of Zephyr. It does not include the C library heap, which uses the rest.

### External RAM

With `CONFIG_SHARED_MULTI_HEAP=y`, the images, the memory of the containers and their logs are always allocated in the external RAM (`SMH_REG_ATTR_EXTERNAL`). Ocre never uses the internal RAM for them in this case.

Something has to add the external RAM to the shared multi heap when the board starts. Some drivers of Zephyr do it, such as `CONFIG_ESP_SPIRAM` for the ESP32-S3. If nobody does it, Ocre cannot start, and the firmware can crash in `ocre_initialize()`. In this case, disable `CONFIG_SHARED_MULTI_HEAP`.

On the boards with an RP2350 and external RAM, such as the [Pico Plus 2 W](../boards/zephyr/pico_plus2_w.md), Ocre enables this option and the driver. Zephyr 4.5.1 does not have the driver, so it is one of our [changes in Zephyr](../../contributing/ChangesInZephyr.md).

On the ESP32 boards, `CONFIG_ESP_SPIRAM` enables both. Zephyr then gives 1 MB to this heap, and Ocre changes the default of `CONFIG_ESP_SPIRAM_HEAP_SIZE` to most of the external RAM. Check the [esp32s3_devkitc](../boards/zephyr/esp32s3_devkitc.md#modules) board.

These are the samples that use the external RAM on the boards that have it:

| Board | Samples | How it is enabled |
|-------|---------|-------------------|
| `b_u585i_iot02a` | Only `firmware` | In the file of the sample for this board, `boards/b_u585i_iot02a.conf` |
| `pico_plus2/rp2350b/m33_0/w` | `mini`, `demo` and `firmware` | By Ocre, for every application |
| `esp32s3_devkitc` | `mini`, `demo` and `firmware` | In the file of each sample for this board |

The pages of the boards say how many containers can run, and what is left of the internal RAM.

On NuttX, the three samples for the Pico Plus 2 W and for the ESP32-S3 also use it, as the heap of the programs.

### Stacks

`CONFIG_DYNAMIC_THREAD_STACK_SIZE` is for the thread of each container, and for the thread of the server for each `ocre` command. The default of Zephyr is only 1 KB for most boards, so always set it. The functions of a WebAssembly container do not use this stack, because they have [another one](../../containers/WritingContainers.md#limits), the one of the interpreter, but the ones of an AOT image do. It is also used by the runtime engine, and by Zephyr when a container uses files or the network.

In the measurement above, a simple container used 2 KB of the 8 KB. To check yours, enable `CONFIG_THREAD_ANALYZER` and `CONFIG_THREAD_NAME`.

`CONFIG_OCRE_INTERPRETER_STACK_SIZE` is for the calls and variables of the functions of a container that is not compiled ahead of time. It is 8192 bytes by default, for each thread of the container, and it is with the memory of the containers, not in the system heap. If it is too small, the container is aborted with `wasm operand stack overflow`.

## Limits

Zephyr allocates many things at build time, so there is a maximum for each of them. These are for all the containers together, if the table does not say something else:

| Option | Default | Needed |
|--------|---------|--------|
| `CONFIG_POSIX_THREAD_THREADS_MAX` | 5 | The threads in the [next table](#threads-mutexes-and-condition-variables) |
| `CONFIG_MAX_PTHREAD_MUTEX_COUNT` | 5 | The mutexes in the next table. The default is only enough for one container with logs, or for two without them |
| `CONFIG_MAX_PTHREAD_COND_COUNT` | 5 | The condition variables in the next table |
| `CONFIG_OCRE_CONTAINER_THREADS` | 4 | The [threads](#threads) that the containers create with `pthread_create()` |
| `CONFIG_HEAP_MEM_POOL_SIZE` | 0 | `CONFIG_DYNAMIC_THREAD_STACK_SIZE` for each running container, and for each `ocre` command that runs at the same time. These threads stay for the next commands, so the first command needs this memory once. With the `ocre` command, also once for its server, if your application starts it in a thread of its own and not in `main()`. Also once for the remote control. Add one more, because Zephyr cannot use the place of a stack again for another one of the same size if there is nothing free next to it. Zephyr uses the sum of what each module asks for if it is larger, and Ocre asks for 32 KB, or 56 KB with the `ocre` command. With stacks of 8 KB, this is enough for 3 containers, or for 4 commands and one container |
| `CONFIG_ZVFS_OPEN_MAX` | 0 | The files and directories that are open in all the containers. Each container with `filesystem` uses one for its root directory, and one for each mount. With logs, each container uses 2, and 2 more if it was created with `-i`, or if it is not detached and was started in a shell. Each `ocre` command that runs uses 9, and the server uses 2 |
| `CONFIG_OCRE_VFS_MAX_FILES` | 16 | This one is for each container: the [virtual files](../../using/vfs/README.md) that it can have open at the same time. Each client of a server is also one. With more, `open()` and `accept()` fail with `EMFILE` |
| `CONFIG_ZVFS_POLL_MAX` | 3. With the `ocre` command 6 or more | The largest number of files and sockets in a `poll()` or `select()` of a container, plus one. Also all the connections and servers of `tcp_client`, `tcp_server` and `net` that wait at the same time, plus one. If it is too small for them, some of them only look for data every 20 ms. The server of the `ocre` command needs `CONFIG_OCRE_MAX_COMMANDS` plus 2, and the build fails with less |
| `CONFIG_NET_MAX_CONTEXTS`, `CONFIG_NET_MAX_CONN` | 6, and 4 or 8. Our firmware has 16 of both | One for each socket of the containers: a connection, a server, or a client that waits for `accept()`. Connections that have ended still need one for a moment, so a download waits up to 5 seconds for a free one. The rest of the firmware shares them, for example SSH and downloads |
| `CONFIG_NET_BUF_RX_COUNT` | 36 or less. Our firmware has 64 | The buffers for what arrives from the network, with 128 bytes each. With `CONFIG_NET_SOCKETS_DGRAM_RX_SHARE`, a UDP socket that nobody reads only keeps a packet if it then has no more of them than are still free: at most a half of all, and the next socket at most a half of the rest. So a packet for UDP that needs more than a half never arrives, but one such socket cannot stop the rest of the network. With many of them, only a few buffers are left for it. This option is only in [our version of Zephyr](../../contributing/ChangesInZephyr.md) |
| `CONFIG_FS_LITTLEFS_NUM_FILES` | 4 | The files that are open in littlefs |
| `CONFIG_FS_LITTLEFS_NUM_DIRS` | 4 | The directories that are open in littlefs, including the root directories and the mounts |
| `CONFIG_OCRE_MAX_COMMANDS` | 4 | The `ocre` commands that run at the same time in all the shells, also the ones that wait for a container |

### Threads, mutexes and condition variables

Add the lines that are true for your firmware, and what your own application uses:

| What | Threads | Mutexes | Condition variables |
|------|---------|---------|---------------------|
| Ocre, with one context | 0 | 3, or 4 with [logs](#logs-of-the-containers) | 0 |
| Each container | 1 while it runs | 1 | 1 |
| Each container with virtual files, in addition | 0 | 3 | 1 |
| The server of the `ocre` command | 0 | 1 | 2 |
| Each `ocre` command that runs at the same time | 1 | 1 | 0 |
| The [remote control](#remote-control). Its commands count as `ocre` commands | 1 | 0 | 0 |
| Images from a registry | 0 | 1 | 0 |
| `tcp_client`, `tcp_server` and `net`, for all their files together | 1 | 2 | 1 |
| Each path of `tcp_client`, while the address of a name is looked up | 1 | 0 | 0 |
| Each path of `net`, while addresses are looked up | Up to `CONFIG_OCRE_VFS_NET_LOOKUPS` (2) | 0 | 0 |
| `messages`, for all its files together | 0 | 1 | 0 |
| `stream` and `pipe`, for all their files together | 0 | 1 | 0 |
| `gpio` with `edge`, for all its files together | 0 | 1 | 0 |
| `mmio`, for all its files together | 0 | 1 | 0 |

For example, this is exactly enough for 8 containers with logs and without virtual files, which run at the same time. Then the next one fails with `Not enough space`:

```text
CONFIG_POSIX_THREAD_THREADS_MAX=8
CONFIG_MAX_PTHREAD_MUTEX_COUNT=12
CONFIG_MAX_PTHREAD_COND_COUNT=8
CONFIG_HEAP_MEM_POOL_SIZE=73728
```

With the `ocre` command, 4 commands at the same time and images from a registry, add 4 threads, 6 mutexes, 2 condition variables, and 4 stacks in the heap. If the server of the command is not in `main()`, it needs one more stack, and a thread if this is a POSIX thread.

**The capability `networking` needs virtual files:** with `CONFIG_OCRE_VFS_NET`, each container with this capability also has the virtual file `/net`. So it needs what the table says for a container with virtual files, also if it only uses the functions for sockets.

`CONFIG_ZVFS_OPEN_MAX` is both the limit of the containers and a request to Zephyr. If it is less than what all the modules need, the build prints a warning, and Zephyr uses the larger number. This also happens with the samples of Ocre. But the limit for the files of the containers does not change.

## Storage

The images and the files of the containers are in the working directory, which is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` (`/lfs/ocre`) if the application gives `NULL` to `ocre_create_context()`. The parent directory has to exist, so a file system must be mounted in `/lfs`.

1. Define a partition with the label `storage_partition` in the devicetree. Many boards already have it. If not, or to change its size, use an overlay. There are examples in the `boards` directory of the samples.

   Look at its size: an image, one container and the directories of Ocre need about 80 KB, even with a small program such as `hello-world`. littlefs also needs free space to write, so make it larger than this. For example, `native_sim` only has 16 KB. Then copy the overlay of this board from `src/samples/mini/zephyr/boards` to the directory `boards` of your application.

2. Mount it when the board starts. Copy `fstab.overlay` from one of the samples to your application, and add it in `CMakeLists.txt`, before `find_package(Zephyr)`:

   ```cmake
   list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)
   ```

littlefs formats the partition if it is empty.

With `CONFIG_OCRE_MERGE_HEX=y`, the build also makes the content of this partition, with the container images that you choose with the [build-time variables](../Zephyr.md#build-time-variables). For `native_sim`, it always does. These options describe it:

| Option | Default |
|--------|---------|
| `CONFIG_OCRE_STORAGE_PARTITION` | Yes, if `storage_partition` exists |
| `CONFIG_OCRE_STORAGE_PARTITION_ADDR` | From the devicetree |
| `CONFIG_OCRE_STORAGE_PARTITION_SIZE` | From the devicetree |
| `CONFIG_OCRE_STORAGE_PARTITION_BLOCK_SIZE` | From the devicetree, or 4 KB |
| `CONFIG_OCRE_MERGE_HEX` | No. If enabled, [`merged.hex` or `merged.bin`](../Zephyr.md#mergedhex) has both the firmware and the partition |

Only change the first ones if the values from the devicetree are not correct. The address must be the one that the processor uses to read the flash. Otherwise, `merged.hex` writes the images in the wrong place.

[Building for Zephyr](../Zephyr.md#storage-partition) has more information about the build, and [State information](../../how-it-works/StateInformation.md) about the files.

## If something fails

The commands say why they fail, and in your own application, the [last parameter of the functions](OcreLibrary.md#why-something-failed) has the reason. For the problems of the system, the log of Zephyr has more details.

| Problem | Possible reason |
|---------|-----------------|
| Crash in `ocre_initialize()` | `CONFIG_SHARED_MULTI_HEAP=y`, but there is no external RAM. Or the stack of the thread is too small |
| `Failed to create directory ...` when the context is created | The file system is not mounted, or the parent of the working directory does not exist. With `No space left on device`, the [storage partition](#storage) is too small |
| `LFS_ERR_NOSPC` in the build | The storage partition is too small for the images |
| `The program has ... KB, and no free block of memory is large enough` | The program does not fit in the [memory](#memory) |
| `Failed to initialize the container: Not enough space` | The log has `Failed to initialize mutex: rc=12`: increase `CONFIG_MAX_PTHREAD_MUTEX_COUNT`. Or `Failed to initialize stop conditional variable: rc=12`: increase `CONFIG_MAX_PTHREAD_COND_COUNT` |
| `Failed to create the thread of the container, probably there is not enough memory: ...` | The log has `Failed to create thread: rc=11`: increase `CONFIG_POSIX_THREAD_THREADS_MAX`. With `rc=22`, there is no memory for the stack: increase `CONFIG_HEAP_MEM_POOL_SIZE` |
| `WAMR Zephyr thread create failed: worker pool exhausted` | The containers use all their [threads](#threads). Increase `CONFIG_OCRE_CONTAINER_THREADS` |
| `WAMR Zephyr thread create failed: pool is not prepared` | `CONFIG_OCRE_CONTAINER_THREADS` is 0 |
| `Too many commands are running` | Increase [`CONFIG_OCRE_MAX_COMMANDS`](#the-ocre-command) |
| `Too many open files`, or `The connection was closed before the answer` | Increase `CONFIG_ZVFS_OPEN_MAX`. Each command [needs 9](#limits) |
| `Not enough memory to run the command` | There is no memory for the stack of its thread, or no thread left: increase `CONFIG_HEAP_MEM_POOL_SIZE` or `CONFIG_POSIX_THREAD_THREADS_MAX` |
| `Failed to initialize the virtual files: ...` | Increase `CONFIG_MAX_PTHREAD_MUTEX_COUNT` or `CONFIG_MAX_PTHREAD_COND_COUNT` |
| `'...' needs the virtual files, which are not enabled. ...` | Enable [`CONFIG_OCRE_VFS`](../../using/vfs/README.md#zephyr). It is also needed for a mount of a file, or with `:ro` |
| `Failed to instantiate module` in the log | Not enough memory for the container, or a directory of a mount does not exist anymore. Or there are too many open directories: `CONFIG_FS_LITTLEFS_NUM_DIRS`. Each running container with `filesystem` needs one for its root directory, and one for each mount |
| The container cannot open files or connect | The option of the capability is not enabled, or a [limit](#limits) was reached |
| Crash when the container is running | `CONFIG_DYNAMIC_THREAD_STACK_SIZE` is too small, or `CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE` for a container with [threads](#threads). Enable `CONFIG_STACK_SENTINEL` or `CONFIG_HW_STACK_PROTECTION` to know it |
| A long command on the serial console does nothing until you press Enter again, or its end is missing | It arrived faster than the shell reads, for example because you pasted it. Set `CONFIG_SHELL_BACKEND_SERIAL_RX_RING_BUFFER_SIZE=256`, as the `firmware` sample does |
| `Only http is supported. This firmware has no https` | Enable [`CONFIG_OCRE_DOWNLOAD_HTTPS`](#downloads-with-https) |
| `This firmware has no trusted certificates for https` | Choose them with [`OCRE_HTTPS_CA_FILES`](#trusted-certificates) |
| `Failed to use the trusted certificates` | One of them has an algorithm that is not enabled, or there is not enough memory |
| `The certificate of ... is not trusted` | The certificate authority of the server is not one of the [trusted certificates](#trusted-certificates) |
| `The certificate of the server is not for ...` | The URL must have one of the names in the certificate. An IP address only works if it is there |
| `The certificate of ... has expired, or is not valid yet` | Also possible if the [clock](#expired-certificates) is not set |
| `Too many redirections`, or `The URL of the redirection is too long` | For `ocre load`, use the URL where the file really is. The [limits](../../using/cli/ocre.md#differences-between-the-systems) are fixed |
| `The server redirects from https to http` | This is never allowed. For `ocre load`, use the http URL directly, if you trust the network |
| `The TLS handshake with ... failed` | The [server](#servers) does not support TLS 1.3 or the algorithms, or there is not enough memory |
| There are no images | The partition was not written, or `CONFIG_OCRE_MERGE_HEX` is not enabled. Check [merged.hex](../Zephyr.md#mergedhex) |

For more details, set `CONFIG_OCRE_LOG_LEVEL_DBG=y` and `CONFIG_OCRE_WAMR_LOG_LEVEL=4`.
