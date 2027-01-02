<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Configuration for NuttX

This page is for developers of an application that uses Ocre on NuttX. It explains how to choose its configuration: which options to enable, how much memory is needed, and what to do if something fails.

To add Ocre to an application, check [NuttX application](CustomNuttxApplication.md). To support a new board, check [Add a NuttX board](../boards/AddNuttxBoard.md). [Configuration for Zephyr](ZephyrConfiguration.md) is the same page for that system: most of the options of Ocre have the same names, but other defaults.

## Start from this

These options are enough for an application that runs one simple container, such as the `mini` sample. Add them to the configuration of your board:

```text
CONFIG_SYSTEM_OCRE=y

# Your application uses the library, so there is no ocred
# CONFIG_SYSTEM_OCRE_DAEMON is not set

# Sockets, and pipes for the input of the containers. A network device is not necessary
CONFIG_NET=y
CONFIG_NET_IPv4=y
CONFIG_NET_LOCAL=y

# Lock of the working directory
CONFIG_FS_LOCK_BUCKET_SIZE=8

# Random numbers
CONFIG_DEV_URANDOM=y

# Milliseconds. With 0, a container that only computes never lets another container run
CONFIG_RR_INTERVAL=10

# The files of an image have names of 71 characters. The default is only 32
CONFIG_NAME_MAX=128

# The texts of the errors. Without it, a message has "Unknown error 2" and not "No such file or directory"
CONFIG_LIBC_STRERROR=y
```

Also mount a file system for the [storage](#storage). Then enable the features that your containers need.

If you call the Ocre Library, give 8 KB of stack to that thread. For a program of the shell, this is `STACKSIZE` in its `Makefile`.

These are the options that Ocre needs. If one is missing, "Ocre container runtime" is not in the menu:

| Option | Why |
|--------|-----|
| `CONFIG_BUILD_FLAT` | It is the only build that is supported |
| `CONFIG_NET`, `CONFIG_NET_LOCAL`, and `CONFIG_NET_IPv4` or `CONFIG_NET_IPv6` | Sockets, and the pipes for the input of the containers, which `CONFIG_NET_LOCAL` enables. A network device is not necessary |
| `CONFIG_DEV_URANDOM` | Random numbers, from `getrandom()`. `CONFIG_DEV_RANDOM` alone is not enough |
| `CONFIG_DEV_NULL` | Input of the detached containers. It is enabled if `CONFIG_DEFAULT_SMALL` is not |
| `CONFIG_INTERPRETERS_WAMR` | **It must be disabled**, because Ocre brings its own version of this runtime engine |
| `CONFIG_FS_LOCK_BUCKET_SIZE` | Lock of the working directory. It must not be 0 |
| `CONFIG_DISABLE_PTHREAD` | It must be disabled |

`src/samples/firmware/nuttx` has complete configurations: `prj.conf` is for all the boards, and the directory `boards` has a file for each one.

## Features

By default, containers can only [compute, read the clocks, get random numbers, and use their standard input, output and error](../../containers/WritingContainers.md#capabilities). What else they can use is the decision of the application. **If a container asks for a capability that is not enabled here, it is ignored without an error.** The exception is `ocre:shared_heap`: without `CONFIG_OCRE_SHARED_HEAP`, the container is not created.

| Option | What it enables | Capability of the container | Default |
|--------|-----------------|-----------------------------|---------|
| `CONFIG_OCRE_FILESYSTEM` | A root directory for the container | `filesystem` | No |
| `CONFIG_OCRE_KEEP_CONTAINERS` | The containers are [still there after a restart](ContainerLifetime.md#containers-after-a-restart). It needs `CONFIG_OCRE_FILESYSTEM` | None | Yes, with `ocred` and `CONFIG_OCRE_FILESYSTEM` |
| `CONFIG_OCRE_NETWORKING` | Sockets, with TCP and UDP. It [needs the network of NuttX](#networking) | `networking` | No |
| `CONFIG_OCRE_VFS_NET` | The network as [virtual files](../../using/vfs/drivers/net.md), with TCP. For UDP, it also needs [`CONFIG_OCRE_VFS_NET_UDP`](../../using/vfs/drivers/net.md#udp-on-nuttx-and-zephyr) | `networking` | Yes, with `CONFIG_OCRE_VFS`, IPv4 and TCP |
| `CONFIG_OCRE_SHARED_HEAP` | Memory that is shared by containers | `ocre:shared_heap` | No |
| `CONFIG_OCRE_VFS` | [Virtual files](../../using/vfs/README.md#nuttx), with an option for each driver. It enables `CONFIG_EVENT_FD`. Without it, a container that needs them is not created | None. Use the option `-D` | No |
| `CONFIG_OCRE_WAMR_AOT` | Programs compiled to native code. This was not tested | None | No |
| `CONFIG_SYSTEM_OCRE_DAEMON` | [`ocred`](../../using/modes/monolithic.md#on-nuttx), and the [client library](ClientLibrary.md#nuttx) | None | Yes, with the options that it needs |
| `CONFIG_SYSTEM_OCRE_CLI` | The [`ocre` command](#the-ocre-command). Without it, only applications can control `ocred` | None | Yes, with `ocred` |
| `CONFIG_NETUTILS_WEBCLIENT` | `ocre_context_pull_image()` and `ocre_context_download_image()`, to download images with http. This is an option of the NuttX applications | None | No |
| `CONFIG_OCRE_IMAGE_GZIP` | [Images](#images) that are compressed with gzip | None | Yes |
| `CONFIG_OCRE_DOWNLOAD_HTTPS` | Downloads with [https](#downloads-with-https) | None | No |

[Writing containers](../../containers/WritingContainers.md#capabilities) explains what each capability gives.

### The ocre command

`CONFIG_SYSTEM_OCRE_DAEMON` and `CONFIG_SYSTEM_OCRE_CLI` add the programs [`ocred` and `ocre`](../../using/modes/monolithic.md#on-nuttx) to the shell of NuttX. They need these options of NuttX:

| Option | Why |
|--------|-----|
| `CONFIG_NET_LOCAL_SCM` | `ocre` gives its terminal to `ocred` |
| `CONFIG_NETUTILS_WEBCLIENT` | `ocre pull`, and `ocre load` with a URL |

And these ones make it work well. Our firmware has all of them:

| Option | Why |
|--------|-----|
| `CONFIG_TTY_SIGINT`, `CONFIG_SIG_DEFAULT` | [Ctrl-C](../../using/modes/monolithic.md#ctrl-c-and-ctrl-d) ends a program |
| `CONFIG_SIG_SYSCALL_DEFER` | Ctrl-C lets a function of NuttX finish before the program ends. **Without it, NuttX can crash.** It is new, and comes with one of the [patches](../../contributing/ChangesInNuttx.md). The build then needs the library `libelf` |
| `CONFIG_SCHED_PROCESS_GROUPS` | Ctrl-C ends all the programs of a pipe |
| `CONFIG_MM_TASK_HEAP` | Without it, the memory of a program that Ctrl-C ends is lost. The `ocre` command then has its own memory, with `CONFIG_SYSTEM_OCRE_HEAPSIZE` |
| `CONFIG_NSH_PIPELINE` | [Pipes](../../using/modes/monolithic.md#files-and-pipes) |
| `CONFIG_NSH_MAXARGUMENTS`, `CONFIG_LINE_MAX` | By default, the shell only accepts 7 arguments. For example, `32` and `512` |
| `CONFIG_UART0_RXBUFSIZE`, or the one of your console | If a long command arrives at once, for example because you paste it, what does not fit here is lost. For example, `1024` |
| `CONFIG_INIT_STACKSIZE`, `CONFIG_SYSTEM_NSH_STACKSIZE`, `CONFIG_NETUTILS_DROPBEAR_SHELL_STACKSIZE` | The [stacks](#stacks) of the shells |
| `CONFIG_PRIORITY_INHERITANCE` | The containers have a lower [priority](#threads). Without this option, `ocred` can wait for a lock of a container that does not get the processor |

These are its own options:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_START_DELAY` | 5 | How many seconds after the start of `ocred` the containers [start again](../../using/modes/monolithic.md#after-a-restart). With 0, there is no time to remove a container that resets the device. Only with `CONFIG_OCRE_KEEP_CONTAINERS` |
| `CONFIG_OCRE_MAX_COMMANDS` | 8 | How many `ocre` commands can run at the same time, from 2 to 64 |
| `CONFIG_SYSTEM_OCRE_HEAPSIZE` | 16384, or 1114112 in the simulator | Memory of the `ocre` command, in bytes, in addition to its stack. If a command needs more, it fails with a message: with the default, this is `ocre images` with more than about 50 images |
| `CONFIG_OCRE_SOCKET_PATH` | `/var/run/ocre.sock` | The local socket of `ocred` |
| `CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY` | 100 | Priority of `ocred`, from 2 to 255. The containers have [one less](#threads) |

### Remote control

`CONFIG_OCRE_REMOTE` lets the `ocre` command of a computer [control the containers](../../using/RemoteControl.md#nuttx-and-zephyr) over the network. It is off by default. Besides the network, it needs the encryption, and a source of random numbers in the hardware, as the [downloads with https](#downloads-with-https). With the same options as there, add:

```text
CONFIG_OCRE_REMOTE=y
CONFIG_MBEDTLS_SSL_SRV_C=y
```

In a firmware that already has these downloads, it needs about 17 KB of flash and less than 1 KB of RAM more, without the clients.

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_REMOTE_KEY_FILE` | `/data/ocre.key` | The file with the keys of the clients. If it is not there when `ocred` starts, there is no remote control |
| `CONFIG_OCRE_REMOTE_ADDRESS` | `tcp://0.0.0.0:7376` | Where `ocred` listens |
| `CONFIG_OCRE_REMOTE_MAX_CLIENTS` | 2 | How many remote commands can run at the same time, from 1 to 16. They also count for `CONFIG_OCRE_MAX_COMMANDS`. Each one needs memory for the encryption: `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN`, `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` and about 20 KB more |
| `CONFIG_OCRE_REMOTE_WITHOUT_KEY` | `n` | **Everybody who can reach the device controls it.** Only for tests. Then it does not need the encryption |

### SSH

The SSH server for the [shell over the network](../../using/RemoteShell.md#nuttx) is `dropbear`, from the NuttX applications. Our firmware has it, and can be built [without it](../samples/firmware.md#without-ssh). In your own system, it needs a network, and these options:

```text
CONFIG_NETUTILS_DROPBEAR=y
# Start it together with the shell. This also adds the command useradd
CONFIG_NSH_DROPBEAR=y
# Higher than the shell, so that a container never blocks it
CONFIG_NETUTILS_DROPBEAR_PRIORITY=110

# The key and the passwords, in the flash
CONFIG_NETUTILS_DROPBEAR_HOSTKEY_PATH="/data/ssh_host_key"
CONFIG_FSUTILS_PASSWD=y
CONFIG_FSUTILS_PASSWD_PATH="/data/passwd"

# What it needs from NuttX
CONFIG_ALLOW_BSD_COMPONENTS=y
CONFIG_CRYPTO=y
CONFIG_CRYPTO_CRYPTODEV=y
CONFIG_CRYPTO_CRYPTODEV_SOFTWARE_CRYPTO=y
CONFIG_CRYPTO_RANDOM_POOL=y
CONFIG_CRYPTO_SW_AES=y
CONFIG_PSEUDOTERM=y
CONFIG_PSEUDOTERM_RXBUFSIZE=1024
CONFIG_SCHED_HAVE_PARENT=y
CONFIG_SCHED_CHILD_STATUS=y
CONFIG_SCHED_WAITPID=y
CONFIG_LIBC_GAISTRERROR=y
CONFIG_ARCH_SETJMP_H=y
CONFIG_NETUTILS_CODECS=y
CONFIG_CODECS_BASE64=y

# For scp
CONFIG_PIPES=y

# SSH does not need DES, whose license wants an acknowledgement in the advertising of your product
# CONFIG_CRYPTO_SW_DES is not set
```

With `CONFIG_PSEUDOTERM_RXBUFSIZE`, so many characters can wait if the user types and nobody reads them. If it is full, also Ctrl-C has to wait. The default is 256, and Linux has 4095.

The two files must be in a file system that is still there after a restart. The directories must exist. By default, both files are in `/etc`, which cannot be written on most boards.

The server creates its key when it starts for the first time. This is only secure with [good random numbers](#random-numbers), as for https. **The simulator has none, so others can predict the key there.** Only use the server for tests there. QEMU has them, with a [device](../boards/nuttx/qemu.md#start).

This has a cost, which was measured with our firmware:

| | Pico Plus 2 W | ESP32-S3 |
|---|---|---|
| Flash | About 175 KB | About 175 KB |
| Static RAM | About 4 KB | About 4 KB |
| Heap, with one user connected | About 134 KB | About 127 KB of the external RAM, and 7.4 KB of the internal one |

About half of the heap is already needed while the server waits. Most of this is its stack.

These options have a default that is usually right:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_NETUTILS_DROPBEAR_PORT` | 2222 | The port. The usual one for SSH is 22 |
| `CONFIG_NETUTILS_DROPBEAR_STACKSIZE` | 65536 | The stack of the server, in bytes. In our test in QEMU, one login used 5928 |
| `CONFIG_NETUTILS_DROPBEAR_SHELL_STACKSIZE` | 8192 | The stack of the shell |
| `CONFIG_NETUTILS_DROPBEAR_SCP` | Yes, with `CONFIG_PIPES` | Copy files with `scp` |
| `CONFIG_NSH_DISABLE_DROPBEARSTART` | No | Do not start the server together with the shell. Then type `dropbear &`. Our firmware does this, because the random numbers of the ESP32-S3 are only good while its Wi-Fi is on, and the server creates its key at the first start |

The NuttX documentation has [more about it](https://nuttx.apache.org/docs/latest/applications/netutils/dropbear/index.html).

### Networking

`CONFIG_OCRE_NETWORKING` needs the network of NuttX with IPv4:

```text
CONFIG_NET=y
CONFIG_NET_IPv4=y
CONFIG_NET_TCP=y
CONFIG_NET_UDP=y
CONFIG_OCRE_NETWORKING=y
```

Also set these options, if you need what they are for:

| Option | When you need it |
|--------|------------------|
| `CONFIG_NETDB_DNSCLIENT=y` | For names, such as `ghcr.io` |
| `CONFIG_NET_UDP_NPOLLWAITERS=2` | For UDP in the virtual files, because a container and Ocre wait for the same socket. The default is 1, and then `CONFIG_OCRE_VFS_NET_UDP` is not possible |
| `CONFIG_NET_USRSOCK_NPOLLWAITERS=2` | If your device uses `CONFIG_NET_USRSOCK`, as the simulator does. With 1, a server in a container works, but it never waits, and uses all the time of the processor |
| `CONFIG_NET_LOOPBACK=y` | If a container uses the server of another one in the same device, with the address `127.0.0.1` |

Ocre enables the other options that it needs: `CONFIG_NET_SOLINGER` and `CONFIG_NET_TCP_WRITE_BUFFERS`, and for the virtual files `CONFIG_NET_TCPBACKLOG`, `CONFIG_NET_TCP_KEEPALIVE` and `CONFIG_NET_BINDTODEVICE`. The data that waits to be sent uses the buffers of `CONFIG_IOB_NBUFFERS`. Our tests have 128 of them.

`CONFIG_OCRE_NETWORKING` does not configure the network interface. The user or the application has to do it, for example with `ifup` and `renew` in the shell. Ocre does not wait for the network either.

**With Wi-Fi,** also set these four options. By default, NuttX only waits 0.1 seconds for the hardware address of another device. If this device saves power, it can need longer, and then the first connection to it fails with `No route to host`. Our firmware waits up to 3 seconds:

```text
CONFIG_ARP_SEND_MAXTRIES=15
CONFIG_ARP_SEND_DELAYMSEC=200
CONFIG_NET_ARP_MAXAGE_UNREACHABLE=0
CONFIG_NETUTILS_DHCPC_RETRIES=10
```

The third one is for clients that connect to the device. NuttX also needs their hardware address to answer, and with Wi-Fi this request or its answer can get lost. By default, NuttX then sends nothing to this client for 10 seconds, and many clients give up before.

The last one is for `renew`, which asks the router for an address. After a restart of the device, some routers only answer a later request. `renew` first asks for an offer, and then for the address. By default, it gives up after 3 requests without an answer in one of these two steps, which are 9 seconds. With 10, one step can take 30 seconds, and both together almost a minute.

### Images

The code that reads an [image](../../using/Images.md) is always in the firmware. These parts are options:

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_IMAGE_MAX_FILES` | 256 | How many [files](../../containers/ImageFormat.md#files-of-an-image) an image can have. Each one needs about 40 bytes and the length of its path, for each container that exists |
| `CONFIG_OCRE_SIGNATURE_P384` | [Not always](#signatures) | [Signatures of images](../../using/SignedImages.md) with keys of the type ECDSA P-384, the usual one |
| `CONFIG_OCRE_SIGNATURE_P521` | [Not always](#signatures) | The same for ECDSA P-521. Without both options, the firmware [accepts every image and stores no signature](../../using/SignedImages.md#trust-a-key) |
| `CONFIG_OCRE_ONLY_SIGNED_IMAGES` | No | Only accept [images that a trusted key has signed](../../using/SignedImages.md#only-run-signed-images). Without a valid key, no image is accepted. This turns on the two options before, if the firmware has [what they need](#signatures). Without both of them, the build fails |
| `CONFIG_OCRE_TRUST_FILES` | None | [Public keys](../../using/SignedImages.md#trust-a-key) that are a part of the firmware: absolute paths of files in the PEM format, separated by spaces. The build fails if one of them has a type that is not enabled |
| `CONFIG_OCRE_IMAGE_GZIP` | Yes | Images that are [compressed](../../containers/ImageFormat.md#layers). It needs 4 to 5 KB of flash, and 41 KB of the heap while an image is pulled or loaded. Without it, such an image is refused: `Layer 1 is compressed with gzip, and this firmware cannot read it. Build the image with 'compression=uncompressed'` |

While an image is pulled or loaded, Ocre also needs about 14 KB of the heap, measured on Linux with an image whose JSON files, the manifest and the config, have less than 1 KB each. Larger ones need more: about twice the size of the manifest, and four times the size of the config. Each one can have up to 64 KB. This does not include the network, https and gzip.

### Signatures

Mbed TLS checks the [signatures](../../using/SignedImages.md) of the images. The options `CONFIG_OCRE_SIGNATURE_P384` and `CONFIG_OCRE_SIGNATURE_P521` are only there with `CONFIG_CRYPTO_MBEDTLS`. The other options that they need are on by default in Mbed TLS: `CONFIG_MBEDTLS_ECDSA_C`, and the curve and the hash of each type. They need no random numbers.

They are on by default if the firmware already has [https](#downloads-with-https) or the [remote control](#remote-control), or if `CONFIG_OCRE_ONLY_SIGNED_IMAGES` is on. In the other firmwares, turn on the types that you want.

In our firmware for the Pico Plus 2 W, this needs 7 KB of flash with https and 31 KB without it, and no static RAM. With only one of the types, it is less than 1 KB smaller, because Mbed TLS keeps the tables of all its curves. A check needs up to 11 KB of the heap, and up to 2.5 KB of the stack. [This is how long it takes](../../using/SignedImages.md#create-a-key-pair).

### Downloads with https

By default, the downloads only support http. With `CONFIG_OCRE_DOWNLOAD_HTTPS=y`, they also support https, which almost all the registries need. NuttX needs these options, and a source of random numbers in the hardware. Most of them are in `src/samples/firmware/nuttx/https.conf`, which our firmware uses. The certificates come from the option `-t` of its script, and the check of the date is off:

| Option | What it is |
|--------|------------|
| `CONFIG_CRYPTO_MBEDTLS` | Mbed TLS, from the NuttX applications |
| `CONFIG_OCRE_DOWNLOAD_HTTPS` | https for `ocre pull` and `ocre load` |
| `CONFIG_OCRE_HTTPS_CA_FILES` | The [trusted certificates](#trusted-certificates) |
| `CONFIG_MBEDTLS_HAVE_TIME_DATE` | Refuse [expired certificates](#expired-certificates), if the device knows the date |
| `CONFIG_MBEDTLS_SSL_PROTO_TLS1_2` | Older [servers](#servers). Without it, only TLS 1.3 |
| `CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` | `2048` saves memory. A longer request, for example with the token of a registry, is sent in several parts |

This has a cost: on the Pico Plus 2 W, https needs 151 KB of flash and 10 KB of static RAM, together with the check of [signatures](#signatures). During a download, it needs up to 90 KB of the heap, and half of the 8 KB of a stack in `ocred` (`CONFIG_OCRE_COMMAND_STACK_SIZE`), measured on an ESP32-S3. If you do not need it, disable it in our firmware with a file for `-c` that has this line:

```text
# CONFIG_OCRE_DOWNLOAD_HTTPS is not set
```

#### Trusted certificates

The certificate of the server and its name are always verified. NuttX has no list of certificate authorities, so you have to choose the ones that you trust. Without any, every download with https fails.

Give their files to the build with `CONFIG_OCRE_HTTPS_CA_FILES`: absolute paths, separated by spaces. Each one is in the PEM or DER format. For our firmware, the option `-t` of the script does it, and the simulator and QEMU have a [default](../samples/firmware.md#https-with-nuttx). For example, the Devcontainer already has the files of these two, which are the ones for `ghcr.io`:

```sh
src/samples/firmware/nuttx/build.sh -t /etc/ssl/certs/ISRG_Root_X1.pem -t /etc/ssl/certs/Sectigo_Public_Server_Authentication_Root_R46.pem esp32s3-devkit
```

They are part of the firmware, so to change them, the firmware has to be updated. Only choose the ones that your servers need, because each download reads all of them into RAM.

If a server redirects to another one, you need the authorities of both. Almost all the registries do this. For example, the programs of `ghcr.io` are on `pkg-containers.githubusercontent.com`. If one is missing, the message has the name of the server.

#### Expired certificates

With `CONFIG_MBEDTLS_HAVE_TIME_DATE=y`, a certificate that has expired is refused. For this, the device must set its clock before it downloads something. Until then, all the downloads with https fail.

This option is on by default in NuttX. It is off in our samples, because the boards do not know the date after a reset. Then a certificate that has expired is **accepted**. So if somebody steals the key of an old certificate of your server, it can be used forever.

#### Random numbers

TLS is not secure if the random numbers can be predicted. So the option is not there if `/dev/urandom` calculates them (`CONFIG_DEV_URANDOM_XORSHIFT128` and `CONFIG_DEV_URANDOM_CONGRUENTIAL`), as in the simulator. It needs a driver for the hardware (`CONFIG_DEV_URANDOM_ARCH`), or the entropy pool of NuttX (`CONFIG_DEV_URANDOM_RANDOM_POOL`). In QEMU, this is `CONFIG_DRIVERS_VIRTIO_RNG`, which gets the numbers of your computer. For the simulator, there is `CONFIG_OCRE_TLS_TEST_RANDOM`, which allows https without security. It does not exist for a device.

The driver [`random`](../../using/vfs/drivers/random.md) has the same problem, and decides it for itself. Without its option `nowait`, it needs one of these:

- `CONFIG_DEV_RANDOM`, or `CONFIG_DEV_URANDOM_ARCH`: a generator in the hardware.
- `CONFIG_DEV_URANDOM_RANDOM_POOL` together with `CONFIG_BOARD_INITRNGSEED`. The pool also gives numbers before it has collected enough, and Ocre cannot ask it. So the board has to fill it when it starts.

For its tests, there is `CONFIG_OCRE_VFS_RANDOM_TEST`. Never use it in a device.

#### Servers

Our firmware only has TLS 1.3, as the one for Zephyr. Most servers support it: in January 2027, these were GitHub, Docker Hub, Quay, GitLab, and the registries of Amazon, Google, Microsoft and Red Hat. If yours only has TLS 1.2, or if it sends you to another server that only has this one, the download fails with `The TLS handshake with '...' failed`. Then enable this option, which needs 21 KB of flash more on the Pico Plus 2 W:

```text
CONFIG_MBEDTLS_SSL_PROTO_TLS1_2=y
```

In your own application, this is the default of Mbed TLS in NuttX. Disable it if you do not need it.

The default options of Mbed TLS in NuttX have the usual algorithms, with RSA keys and with elliptic curve keys. The URL and the lines of the answer have a maximum length: check `CONFIG_WEBCLIENT_MAXHTTPLINE`, `CONFIG_WEBCLIENT_MAXFILENAME` and `CONFIG_WEBCLIENT_MAXHOSTNAME`. Their defaults are too small for the redirections of some services, so our firmware sets larger ones.

### AOT

`CONFIG_OCRE_WAMR_AOT` was not tested on NuttX. [Writing containers](../../containers/WritingContainers.md#aot-images) explains what is different for these images.

### Shared heap

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_SHARED_HEAP_BUF_SIZE` | 65536 | Size in bytes |

It is allocated for each context, when a container needs it. To give the registers of a device to a container, use the driver [`mmio`](../../using/vfs/drivers/mmio.md).

### Threads

A container can create threads, if its image was [built for them](../../containers/WritingContainers.md#limits). There is no option for this: NuttX allocates each thread when the container creates it.

**Memory.** Each thread needs a stack of `CONFIG_OCRE_CONTAINER_STACK_SIZE`, and `CONFIG_OCRE_INTERPRETER_STACK_SIZE` for its own [stack of the interpreter](../../containers/WritingContainers.md#limits). Both are in the heap, and only while the thread exists.

**Limits.** One container cannot create more than 4. Then `pthread_create()` fails with `EAGAIN`.

**Priority.** NuttX always runs the thread with the highest priority that does not wait. A container, with its threads, has one less than who starts it. With `ocred`, this is 99 by default. The shells, the `ocre` command and `ocred` have 100. So they all answer at once, also while a container calculates without a break. The containers have the same priority as each other, so they share the processor, if `CONFIG_RR_INTERVAL` is not 0.

Think of this if you change priorities, or if you have your own application:

- The shells must have at least the priority of `ocred`: `CONFIG_INIT_PRIORITY`, `CONFIG_SYSTEM_NSH_PRIORITY` and `CONFIG_NETUTILS_DROPBEAR_SHELL_PRIORITY`. Otherwise, a container that never waits blocks the shell, and nobody can type `ocre kill`.
- `CONFIG_SCHED_LPWORKPRIORITY`, 100 by default, must not be below the containers, because the network uses it.
- An application with 100 or more is not disturbed by the containers. But if it never waits, the containers do not run.

### Logs

| Option | Default | Values |
|--------|---------|--------|
| `CONFIG_OCRE_LOG_LEVEL` | 4 | 0 (none), 1 (errors), 2 (warnings), 3 (information) or 4 (debug): the messages of Ocre that are in the build |
| `CONFIG_OCRE_LOG_LEVEL_DEFAULT` | 2 | The same values: the messages that are shown |
| `CONFIG_OCRE_WAMR_LOG_LEVEL` | 2 | 0 (fatal) to 4 (verbose), for the runtime engine |

The messages are written to the standard error of the program that uses the library. For `ocred`, this is the terminal where it was started.

### Logs of the containers

| Option | Default | Description |
|--------|---------|-------------|
| `CONFIG_OCRE_CONTAINER_LOG_SIZE` | 4096 | How many bytes of the output of each container to keep in RAM |

With this, `ocre logs` and `ocre_container_logs()` show the last output of a container, and `ocre attach` the new one. When the log is full, the oldest output is dropped. Nothing is written to the flash, so the logs are lost when `ocred` or your application ends, or when the device restarts.

A detached container then only writes to its log, and not to the console. The other containers write to both. With 0, there are no logs, and all of them write to the console.

The memory is in the heap. It is allocated when the container starts for the first time, and freed when the container is removed.

## Memory

Everything of Ocre is in one heap, the one of `malloc()`: the images, the containers and their stacks. Its size is all the RAM that is not used by something else, or the [external RAM](#external-ram). `free` in the shell shows how much is left.

### How much is needed

These numbers were measured with [our example](../boards/AddNuttxBoard.md#board-specific-configuration) for `mps2-an521`, which is an Arm Cortex-M33 in QEMU, without external RAM. They are from `free`:

| What | Memory |
|------|--------|
| `ocred`, without containers | 15 KB. 8 KB of this are its stack |
| Each container that was created | About 3 to 4 times the size of the program. For example, 56 KB for a program of 17 KB, and 39 KB for one of 10 KB. `ocre image inspect` shows the size |
| Each container that is running, in addition | The memory of the container, plus about 11 KB. 8 KB of this are `CONFIG_OCRE_INTERPRETER_STACK_SIZE` |
| Each container that was started, in addition | `CONFIG_OCRE_CONTAINER_LOG_SIZE` |
| Each thread of a container that is running, in addition | `CONFIG_OCRE_CONTAINER_STACK_SIZE`. For each thread that the container creates, also `CONFIG_OCRE_INTERPRETER_STACK_SIZE` |
| Each `ocre` command that is running, in addition | `CONFIG_SYSTEM_OCRE_STACKSIZE` and `CONFIG_SYSTEM_OCRE_HEAPSIZE` |
| The largest number of `ocre` commands that ran at the same time, for each one | `CONFIG_OCRE_COMMAND_STACK_SIZE` |

A container that waits to start again because of its [restart policy](../../using/cli/ocre.md#ocre-container-create) keeps its stack, but not the rest of what a running container needs. The next run uses the same stack.

The program is in RAM until the container is removed, not only while it runs. If two containers use the same image, it is there twice.

To reduce the memory of a container, check [Writing containers](../../containers/WritingContainers.md#memory).

To these numbers, add the static memory of the firmware. [Flash and memory](../FlashAndMemory.md) has it for our samples. At the end of the build, their script prints it for the boards with an Arm processor.

### External RAM

NuttX decides what the external RAM is used for, with the options of the chip. Ocre has no option for it. It is best if it is the heap of the programs, or a part of it, because this is where the containers are:

| Board | Options | Result |
|-------|---------|--------|
| `pimoroni-pico-plus-2-w` | `CONFIG_RP23XX_PSRAM`, `CONFIG_RP23XX_PSRAM_HEAP_USER` | The external RAM is the heap of the programs. NuttX itself uses the internal RAM |
| `esp32s3-devkit` | `CONFIG_ESP32S3_SPIRAM`, `CONFIG_ESP32S3_SPIRAM_USER_HEAP` | The external RAM is the heap of the programs. NuttX itself uses the internal RAM |

They are in the file of each board in `src/samples/firmware/nuttx/boards`, so the samples `mini`, `demo` and `firmware` all have them. The page of [each board](../Nuttx.md#boards) says what is in which memory, and how much is left.

### Stacks

| Option | Default | What it is for |
|--------|---------|----------------|
| `CONFIG_OCRE_CONTAINER_STACK_SIZE` | 8192, or 65536 in the simulator | Each thread of a container, in bytes |
| `CONFIG_OCRE_INTERPRETER_STACK_SIZE` | 8192 | The calls and variables of the functions of a container that is not compiled ahead of time, in bytes. Each of its threads has one, in the heap. If it is too small, the container is aborted with `wasm operand stack overflow` |
| `CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE` | 8192, or `CONFIG_DEFAULT_TASK_STACKSIZE` if this is more | `ocred`. **It needs at least 8192,** and less is not accepted. In our tests, it used up to 2512 on an ESP32-S3, and with the 2048 that NuttX uses by default, it crashed at the start |
| `CONFIG_OCRE_COMMAND_STACK_SIZE` | 8192, or 65536 in the simulator | The thread in `ocred` for each `ocre` command. It stays for the next command, so there are as many as there were commands at the same time |
| `CONFIG_SYSTEM_OCRE_STACKSIZE` | 4096, or `CONFIG_DEFAULT_TASK_STACKSIZE` if this is more | The `ocre` command. In our tests, it used up to 2640 on an ESP32-S3 |
| `CONFIG_BOARD_INITTHREAD_STACKSIZE` | 2048 | The start of the board. **On an ESP32-S3 whose file system is in the flash, use 4096.** The first start creates the file system in this thread, which needs 1840. With an interrupt at the same moment, 2048 was not enough, and NuttX crashed |
| `CONFIG_INIT_STACKSIZE`, `CONFIG_SYSTEM_NSH_STACKSIZE` | 2048 | The shells of NuttX: the first one, and the ones for pipes. The one with [SSH](#ssh) already has 8192. **Set at least `8192`.** Also 4 KB were not enough: `ps` used 4096 bytes on an ESP32-S3, and NuttX crashed |

The functions of a WebAssembly container do not use these stacks, because they have [another one](../../containers/WritingContainers.md#limits), but the ones of an AOT image do. The stack of a container is used by the runtime engine, and by NuttX when a container uses files or the network. The simulator needs more, because the functions of the computer also use it.

To check yours, enable `CONFIG_STACK_COLORATION`. Then `ps` shows how much of each stack was used.

## Limits

NuttX allocates most things when they are needed, so there are few limits. These are for all the containers together, if the table does not say something else:

| Option | Default | Needed |
|--------|---------|--------|
| `CONFIG_LIBC_OPEN_MAX` | 256 | The files, directories and sockets that are open in the program that runs the containers, such as `ocred` |
| `CONFIG_OCRE_VFS_MAX_FILES` | 16 | This one is for each container: the [virtual files](../../using/vfs/README.md) that it can have open at the same time. Each client of a server is also one. With more, `open()` and `accept()` fail with `EMFILE` |
| `CONFIG_OCRE_VFS_NET_SOCKETS`, `CONFIG_OCRE_VFS_TCP_QUEUE` | 5 and 2 | How many [connections](../../using/vfs/drivers/tcp_server.md#limits) each option `-D` for the network can have at the same time, and how many clients can wait for each server |
| `CONFIG_NET_TCP_PREALLOC_CONNS` | 8 | One for each TCP connection and each server, of all the programs together, for example also of SSH and downloads. `CONFIG_NET_TCP_ALLOC_CONNS` allows more, which are allocated when they are needed. Then also set `CONFIG_NET_TCP_MAX_CONNS`: NuttX keeps the memory of a closed connection for up to 2 minutes, and only takes it back earlier if this limit is reached |
| `CONFIG_NET_PREALLOC_DEVIF_CALLBACKS` | 16 | Up to 4 for each open TCP connection, and one for each closed connection, for up to 2 minutes. If there is none left, a connection cannot send, and waits. **Set `CONFIG_NET_ALLOC_DEVIF_CALLBACKS=4`,** as our firmware does. Then NuttX creates more when they are needed |
| `CONFIG_NET_TCPBACKLOG_CONNS` | 8 | All the clients that wait for `accept()` |
| `CONFIG_NET_UDP_PREALLOC_CONNS` | 8 | One for each UDP socket of all the programs together, also while the address of a name is looked up |
| `CONFIG_OCRE_VFS_NET_LOOKUPS` | 2 | How many names each option `-D` for `net` can [look up at the same time](../../using/vfs/drivers/net.md#limits). Each one needs a thread with a stack of `CONFIG_PTHREAD_STACK_DEFAULT` while it waits |
| `CONFIG_EVENT_FD_NPOLLWAITERS` | 2 | This one is for each container with virtual files: how many of its threads can wait at the same time |
| `CONFIG_DEV_GPIO_NPOLLWAITERS` | 1 | This one is for each [pin](../../using/vfs/drivers/gpio.md): the files that wait for a change of it, plus one |
| `CONFIG_OCRE_MAX_COMMANDS` | 8 | The `ocre` commands that run at the same time, also the ones that wait for a container |

The other options of Ocre, such as the sizes for the drivers [`messages`](../../using/vfs/drivers/messages.md#differences-between-the-systems) and [`stream`](../../using/vfs/drivers/stream.md#differences-between-the-systems), are in `nuttx/ocre/Kconfig`, with their help.

## Storage

The images and the files of the containers are in the working directory, which is `CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY` (`/data/ocre`) if the application gives `NULL` to `ocre_create_context()`. `ocred` uses the same one, or the one of its option `-w`. The parent directory has to exist, so a file system must be mounted in `/data`.

1. Find out which device has the flash or the SD card. This depends on the board: some of them mount their file system themselves, and others only register a device in `/dev`. An application can also create it from the driver of the flash.

2. Mount it when the board starts, for example in the startup script `/etc/init.d/rcS`, or in your application. With `autoformat`, littlefs formats the flash if it is empty:

   ```sh
   mount -t littlefs -o autoformat /dev/rpflash /data
   ```

The file system needs directories. **We test it with littlefs, and recommend it,** with these options:

| Option | Default | Why |
|--------|---------|-----|
| `CONFIG_FS_LITTLEFS` | No | The file system |
| `CONFIG_NAME_MAX`, `CONFIG_FS_LITTLEFS_NAME_MAX` | 32 | The longest name of a file. The files of an image have 71 characters, so the default is not enough. Our firmware has 128 |

In our `firmware` sample, [other options](../boards/AddNuttxBoard.md#storage) mount it. The sample also [loads the preloaded images](../Nuttx.md#storage) into it.

[Building for NuttX](../Nuttx.md) has more information about the build, and [State information](../../how-it-works/StateInformation.md) about the files.

## If something fails

| Problem | Possible reason |
|---------|-----------------|
| "Ocre container runtime" is not in the menu, or NuttX does not accept `CONFIG_SYSTEM_OCRE` | One of the [options that Ocre needs](#start-from-this) is missing, or `CONFIG_INTERPRETERS_WAMR` is enabled |
| `NuttX did not accept: ...` | From the script of our samples: another option that this one needs is not enabled, or the board does not have it |
| Crash when `ocred` or your application starts, or in `ps` | A [stack](#stacks) is too small |
| `Failed to create directory '...'` | The [file system](#storage) is not mounted, or the parent of the working directory does not exist |
| `Working directory '...' is in use by another process` | Another program uses the library, for example `ocred`. Only one can do it at a time |
| `Failed to lock working directory '...'` | Set `CONFIG_FS_LOCK_BUCKET_SIZE` |
| `Failed to connect to the daemon at '/var/run/ocre.sock': ...` | Start `ocred` with `ocred &` |
| `Too many commands are running` | Increase [`CONFIG_OCRE_MAX_COMMANDS`](#the-ocre-command) |
| `Not enough memory to run the command` | There is no memory for the stack of its thread in `ocred`, `CONFIG_OCRE_COMMAND_STACK_SIZE` |
| `Failed to create the thread of the container, probably there is not enough memory: ...` | There is no memory for its stack |
| `Failed to connect to '...': No route to host`, but it works the second time | The other device answers too late. Set the options for [Wi-Fi](#networking) |
| `The program has ... KB, and no free block of memory is large enough` | The program does not fit in the [memory](#memory) |
| `Failed to instantiate module` | Not enough memory for the container, or a directory of a mount does not exist anymore |
| `'...' needs the virtual files, which are not enabled. ...` | Enable [`CONFIG_OCRE_VFS`](../../using/vfs/README.md#nuttx). It is also needed for a mount of a file, or with `:ro` |
| The container cannot open files or connect | The option of the capability is not enabled, or a [limit](#limits) was reached |
| `Failed to look for a change of a pin` | Increase [`CONFIG_DEV_GPIO_NPOLLWAITERS`](#limits) |
| Crash when the container is running | `CONFIG_OCRE_CONTAINER_STACK_SIZE` is too small. Enable `CONFIG_STACK_COLORATION`, and check it with `ps` |
| While one container computes, the others do not run | Set `CONFIG_RR_INTERVAL` |
| While one container computes, the shell does not answer | Its [priority](#threads) is lower than the one of `ocred` |
| `ocre pull` and `ocre load` fail with `File name too long` | Increase [`CONFIG_NAME_MAX`](#storage), and the one of the file system |
| `Failed to pull '...'`, `Failed to load image: ...` | The rest of the message is the reason. Check the [list](../../using/cli/ocre.md#if-a-download-fails) |
| `The URL, or a line of the answer, is too long` | Increase the [lengths](#servers) |
| `The TLS handshake with '...' failed` | The [server](#servers) does not support TLS 1.3 or the algorithms, or there is not enough memory |
| A long command does nothing, or its end is missing | It arrived faster than the shell reads, for example because you pasted it, or it is longer than the shell allows. Check the [options of the shell](#the-ocre-command) |

For more details, set `CONFIG_OCRE_LOG_LEVEL_DEFAULT=4` and `CONFIG_OCRE_WAMR_LOG_LEVEL=4`.
