# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""All the unit tests, in one list. Each of them runs on Linux, NuttX and Zephyr, unless there is a reason here.

To add a test, add a line here. Check docs/contributing/tests/UnitTests.md.
"""

from dataclasses import dataclass

LINUX = "linux"
NUTTX = "nuttx"
ZEPHYR = "zephyr"
SYSTEMS = (LINUX, NUTTX, ZEPHYR)


@dataclass(frozen=True)
class Test:
    """A file with the tests of one component"""
    name: str
    file: str  # In tests/unit
    # Other files that are built again for this test, with its options. Its functions replace the ones of the library, but
    # only for the files of the test.
    sources: tuple = ()
    # The same, but only on Linux, because the firmware has them anyway
    linux_sources: tuple = ()
    # And only on the boards: what calls one of the sources, and has to find the one of the test
    board_sources: tuple = ()
    options: tuple = ()  # Such as "NAME" or "NAME=value"
    # Functions that the test replaces for all the code, with __wrap_function(). On the boards, each of them also needs a
    # line in common/board_wrap.c.
    replaces: tuple = ()

    # Only for the exceptions: where it runs, and one of the two reasons why it does not run on the others
    only: tuple = SYSTEMS
    why: str = ""
    # The file under test, if the others do not build it. This is checked with each firmware.
    code: str = ""


# What several tests need. On Linux, it is in the libraries.
HELPERS = (
    "tests/unit/common/board_wrap.c",
    "tests/unit/common/fail_alloc.c",
    "tests/unit/common/files.c",
    "tests/unit/common/worker.c",
    "tests/unit/ocre/fake_runtime.c",
    "tests/unit/ocre/ocre_fixture.c",
    "tests/unit/ocre/oci/oci_fixture.c",
    "tests/unit/vfs/mounted.c",
)

HELPERS_FOR = {
    LINUX: (),
    NUTTX: ("tests/unit/common/capture.c", "tests/unit/common/worker_nuttx.c"),
    ZEPHYR: ("tests/unit/common/capture_zephyr.c", "tests/unit/common/http_server.c",
             "tests/unit/common/worker_zephyr.c"),
}

# Where the tests and the code under test find their headers
INCLUDES = (
    "tests/unit/common",
    "tests/unit/ocre",
    "tests/unit/ocre/oci",
    "tests/unit/vfs",
    "src/common/include",
    "src/ipc/include",
    "src/ocre",
    "src/ocre/include",
    "src/platform/include",
    "src/programs/common",
    "src/runtime/include",
    "src/runtime/wamr-wasip1/include",
    "src/shell/include",
    "src/uthash/include",
    "src/vfs/include",
)

# Files that the tests read with read_repository_file(). The firmware has them.
DATA = (
    "docs/how-it-works/ControlProtocol.md",
    "tests/unit/ocre/oci/data/buildx-gzip.tar.gz",
    "tests/unit/ocre/oci/data/buildx-zstd.tar.gz",
    "tests/unit/ocre/oci/data/buildx.tar.gz",
    "tests/unit/ocre/oci/data/cosign.tar.gz",
    "tests/unit/ocre/oci/data/docker.tar.gz",
    "tests/unit/ocre/oci/data/needs.txt",
    "tests/unit/ocre/oci/data/ocre-image-artifact.tar.gz",
    "tests/unit/ocre/oci/data/ocre-image-gzip.tar.gz",
    "tests/unit/ocre/oci/data/ocre-image-platforms.tar.gz",
    "tests/unit/ocre/oci/data/ocre-image.tar.gz",
    "tests/unit/ocre/oci/data/other.pem",
    "tests/unit/ocre/oci/data/podman-gzip.tar.gz",
    "tests/unit/ocre/oci/data/podman.tar.gz",
    "tests/unit/ocre/oci/data/references.txt",
    "tests/unit/ocre/oci/data/signatures.txt",
    "tests/unit/ocre/oci/data/signed.tar.gz",
    "tests/unit/ocre/oci/data/small.pem",
    "tests/unit/ocre/oci/data/trusted.pem",
)

# Functions that are replaced for all the tests: check common/fail_alloc.h and ocre/fake_runtime.c
REPLACED_FOR_ALL = ("malloc", "calloc", "realloc", "aligned_alloc", "strdup", "ocre_wamr_vtable",
                    "shared_multi_heap_aligned_alloc", "shared_multi_heap_realloc")


TESTS = (
    Test("address", "posix-ipc/address.c", sources=("src/ipc/address.c",)),
    Test("bridge", "programs/bridge.c", sources=('src/programs/common/bridge.c', 'src/ipc/channel.c'), options=('OCRE_IPC_STREAM_CHUNK=1024',), replaces=('getpeername',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("channel", "posix-ipc/channel.c", sources=("src/ipc/channel.c",)),
    Test("client_error", "programs/client_error.c", sources=('src/programs/daemon/client/client.c', 'src/ocre/container_config.c', 'src/ocre/util/string_array.c'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container", "ocre/container.c", replaces=('pthread_create', 'pthread_join', 'pthread_cond_wait', 'pthread_mutex_unlock'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container_config", "ocre/container_config.c"),
    Test("container_files", "ocre/container_files.c", replaces=('ocre_platform_rename_new', 'readdir'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container_input", "ocre/container_input.c", sources=('tests/unit/ocre/fake_stream.c',), linux_sources=('src/ocre/container.c',), options=('CONFIG_OCRE_CONTAINER_LOG_IN_RAM=1', 'CONFIG_OCRE_CONTAINER_LOG_SIZE=512'), replaces=('read', 'write', 'clock_gettime', 'pthread_cond_timedwait', 'ocre_platform_local_is_wanted', 'ocre_platform_is_stream', 'ocre_platform_is_terminal', 'ocre_platform_open_stream', 'ocre_platform_read_available'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container_log", "ocre/container_log.c", sources=('tests/unit/ocre/fake_stream.c',), linux_sources=('src/ocre/container.c',), options=('CONFIG_OCRE_CONTAINER_LOG_IN_RAM=1', 'CONFIG_OCRE_CONTAINER_LOG_SIZE=512', 'CONFIG_OCRE_CONTAINER_INPUT=1'), replaces=('read', 'write', 'usleep', 'clock_gettime', 'pthread_create', 'pthread_cond_wait', 'ocre_platform_local_pipe', 'ocre_platform_open_stream'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container_restart", "ocre/container_restart.c", replaces=('clock_gettime', 'pthread_cond_timedwait', 'pthread_create', 'pthread_join'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("container_store", "ocre/container_store.c",
         replaces=("fsync", "readdir", "rename")),
    Test("context", "ocre/context.c", replaces=('ocre_util_rm_rf', 'ocre_platform_random', 'pthread_mutex_init', 'pthread_cond_init', 'sem_init', 'pthread_mutex_destroy', 'pthread_cond_destroy', 'sem_destroy', 'mkdir'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("detach_keys", "ocre/detach_keys.c"),
    Test("download", "platform/download.c",
         replaces=("fsync", "curl_easy_perform",
                   "curl_easy_setopt", "curl_global_init"),
         only=(LINUX,), code="src/platform/posix/download.c"),
    Test("download_zephyr", "platform/download_zephyr.c",
         sources=("tests/unit/platform/zephyr/fake_http.c",
                  "src/platform/zephyr/download.c"),
         replaces=("clock_gettime", "getaddrinfo", "poll", "socket"), only=(LINUX,),
         why="It has its own headers of Zephyr, with a web client that does what the test wants. With the real one, "
             "the test 'registry' and the command line tests check this file."),
    Test("download_zephyr_https", "platform/download_zephyr.c",
         sources=("tests/unit/platform/zephyr/fake_http.c", "tests/unit/platform/zephyr/fake_tls.c",
                  "src/platform/zephyr/download.c"),
         options=("CONFIG_CSPRNG_ENABLED=1", "CONFIG_OCRE_DOWNLOAD_HTTPS=1",
                  "CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG=3151"),
         replaces=("clock_gettime", "getaddrinfo", "socket"), only=(LINUX,),
         why="As download_zephyr. The command line tests check https with the real web client."),
    Test("error", "ocre/error.c", replaces=("pthread_create",)),
    Test("execute", "programs/execute.c", sources=('tests/unit/ocre/fake_stream.c', 'src/programs/common/execute.c'), linux_sources=('src/ocre/container.c',), options=('CONFIG_OCRE_CONTAINER_LOG_IN_RAM=1', 'CONFIG_OCRE_CONTAINER_LOG_SIZE=512', 'CONFIG_OCRE_CONTAINER_INPUT=1'), replaces=('ocre_platform_open_stream',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("file_alloc_fread", "platform/platform.c", sources=("src/platform/posix/file_alloc_fread.c",), replaces=("read", "fallocate"),
         only=(LINUX,), code="src/platform/posix/file_alloc_fread.c"),
    Test("file_alloc_read", "platform/platform.c", linux_sources=('src/platform/posix/file_alloc_read.c',), replaces=('read', 'fallocate'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("file_mmap", "platform/platform.c", sources=("src/platform/posix/file_mmap.c",), replaces=("read", "fallocate"),
         only=(LINUX,), code="src/platform/posix/file_mmap.c"),
    Test("images", "ocre/images.c", replaces=('ocre_platform_ecdsa_verify', 'read', 'write'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("keep_containers", "ocre/keep_containers.c", sources=('src/ocre/context.c', 'src/ocre/ocre.c'), options=('CONFIG_OCRE_KEEP_CONTAINERS=1',), replaces=('fsync', 'pthread_cond_wait', 'pthread_cond_timedwait'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("key", "posix-ipc/key.c", sources=("src/ipc/key.c",)),
    Test("library", "ocre/library.c", replaces=('ocre_platform_lock_directory',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("line", "ocre/line.c"),
    Test("local", "posix-ipc/local.c", replaces=("sendmsg", "recvmsg"),
         only=(LINUX, NUTTX), code="src/platform/posix/local.c"),
    Test("lock_zephyr", "platform/lock_zephyr.c",
         linux_sources=("src/platform/zephyr/lock.c", "src/platform/zephyr/path.c"), only=(
             LINUX, ZEPHYR), code="src/platform/zephyr/lock.c"),
    Test("log_buffer", "ocre/log_buffer.c"),
    Test("oci_documents", "ocre/oci/documents.c"),
    Test("oci_ecdsa", "ocre/oci/ecdsa.c", only=(LINUX,),
         why="Each signature takes a second in QEMU. The suite lib runs the same tests on the boards."),
    Test("oci_ecdsa_errors", "ocre/oci/ecdsa_errors.c"),
    Test("oci_files", "ocre/oci/files.c"),
    Test("oci_firmware_keys", "ocre/oci/firmware_keys.c",
         options=("OCRE_HAS_FIRMWARE_KEYS",)),
    Test("oci_image_names", "ocre/oci/image_names.c", replaces=("write",)),
    Test("oci_images", "ocre/oci/images.c"),
    Test("oci_info", "ocre/oci/info.c"),
    Test("oci_json", "ocre/oci/json.c"),
    Test("oci_layers", "ocre/oci/layers.c", replaces=(
        "ocre_platform_sha256_create", "ocre_platform_sha256_finish", "ocre_platform_sha256_update")),
    Test("oci_load", "ocre/oci/load.c", replaces=('write', 'fsync', 'rename', 'ocre_platform_get_free_space', 'ocre_platform_malloc', 'ocre_platform_reserve_space', 'ocre_platform_ecdsa_verify'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("oci_names", "ocre/oci/names.c"),
    Test("oci_only_p384", "ocre/oci/one_type_of_keys.c", options=('ONLY_P384',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("oci_only_p521", "ocre/oci/one_type_of_keys.c", options=('ONLY_P521',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("oci_only_signed_images", "ocre/oci/only_signed_images.c"),
    Test("oci_requirements", "ocre/oci/requirements.c"),
    Test("oci_save", "ocre/oci/save.c", replaces=('write',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("oci_settings", "ocre/oci/settings.c"),
    Test("oci_signatures", "ocre/oci/signatures.c", replaces=(
        "ocre_platform_ecdsa_check_key", "ocre_platform_ecdsa_hash", "ocre_platform_ecdsa_verify")),
    Test("oci_store", "ocre/oci/store.c", replaces=("readdir",)),
    Test("oci_tar", "ocre/oci/tar.c"),
    Test("oci_without_gzip", "ocre/oci/without_gzip.c",
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("oci_without_signatures", "ocre/oci/without_signatures.c",
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("output", "programs/output.c", sources=("src/programs/common/output.c",),
         options=("CONFIG_OCRE_CONTAINER_LOG_SIZE=32768",), replaces=("writev", "rename", "pread"),
         only=(LINUX,), code="src/programs/common/output.c"),
    Test("pid_file", "posix-ipc/pid_file.c", sources=("src/programs/daemon/ocred/pid_file.c",),
         only=(LINUX,), code="src/programs/daemon/ocred/pid_file.c"),
    Test("process", "programs/process.c",
         sources=("src/programs/common/process.c", "src/platform/linux/process_name.c",
                  "src/ocre/util/string_array.c"),
         replaces=("fork", "pipe2", "syscall", "opendir"), only=(LINUX,), code="src/programs/common/process.c"),
    Test("protocol", "posix-ipc/protocol.c", sources=("src/ipc/protocol.c",)),
    Test("proxy", "platform/proxy.c"),
    Test("pull", "ocre/pull.c", replaces=('ocre_platform_downloads_open',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try", "platform/random_try.c", sources=("src/platform/posix/random_try.c",),
         replaces=("getrandom", "open", "read"), only=(LINUX,), code="src/platform/posix/random_try.c"),
    Test("random_try_nuttx_arch", "platform/random_try_nuttx.c", options=('CASE_ARCH',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_nuttx_calculated", "platform/random_try_nuttx.c", options=('CASE_CALCULATED',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_nuttx_pool", "platform/random_try_nuttx.c", options=('CASE_POOL',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_nuttx_random", "platform/random_try_nuttx.c", options=('CASE_RANDOM',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_nuttx_seed", "platform/random_try_nuttx.c", options=('CASE_SEED',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_nuttx_test", "platform/random_try_nuttx.c", options=('CASE_TEST',), replaces=('getrandom',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_zephyr_hardware", "platform/random_try_zephyr.c", options=('CASE_HARDWARE',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_zephyr_simulator", "platform/random_try_zephyr.c", options=('CASE_SIMULATOR',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_zephyr_test", "platform/random_try_zephyr.c", options=('CASE_TEST',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("random_try_zephyr_timer", "platform/random_try_zephyr.c", options=('CASE_TIMER',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("registry", "ocre/registry.c", sources=('tests/unit/ocre/fake_registry.c',), replaces=('sleep', 'fsync', 'pthread_mutex_lock', 'ocre_platform_download', 'ocre_platform_downloads_open'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("remote", "posix-ipc/remote.c", only=(LINUX,), code="src/ipc/remote.c"),
    Test("remote_none", "posix-ipc/remote_none.c",
         sources=("src/ipc/remote_none.c", "src/ipc/protocol.c")),
    Test("restart", "ocre/restart.c"),
    Test("server", "posix-ipc/server.c", sources=("src/programs/daemon/ocred/server.c",),
         only=(LINUX,), code="src/programs/daemon/ocred/server.c"),
    Test("shared_heap", "programs/shared_heap.c", sources=("src/programs/common/shared_heap.c",),
         only=(LINUX,), code="src/programs/common/shared_heap.c"),
    Test("shell", "shell/shell.c", sources=('tests/unit/shell/fake_ocre.c',), replaces=('poll',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("storage", "ocre/storage.c"),
    Test("store", "programs/store.c", sources=("src/programs/common/store.c",), replaces=("fsync",),
         only=(LINUX,), code="src/programs/common/store.c"),
    Test("system_socket", "posix-ipc/system_socket.c", sources=("src/ipc/transport.c",),
         options=(
             "OCRE_IPC_DEFAULT_SOCKET_PATH=\"/tmp/ocre-test-system/ocre.sock\"",),
         only=(LINUX,),
         why="It starts a process for each user, to see which daemons the client trusts. A board has no users."),
    Test("terminal_signals", "platform/terminal_signals.c", sources=('src/platform/posix/terminal.c',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("tls", "posix-ipc/tls.c",
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("tls_none", "platform/tls_none.c",
         sources=("src/platform/common/tls_none.c",)),
    Test("transport", "posix-ipc/transport.c",
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("user_directory", "programs/user_directory.c", sources=("src/programs/daemonless/user_directory.c",),
         options=("UID_MAP_FILE=\"uid_map\"",), replaces=("getpwuid",),
         only=(LINUX,), code="src/programs/daemonless/user_directory.c"),
    Test("util", "ocre/util.c", replaces=('mkdir', 'rmdir', 'fdopendir', 'closedir', 'fstatat', 'unlinkat', 'renameat'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs", "vfs/vfs.c", replaces=('pthread_mutex_init', 'pthread_cond_init', 'pthread_condattr_init'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_bind", "vfs/bind.c", replaces=('open', 'openat', 'fstat', 'lseek', 'fsync'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_gpio", "vfs/gpio.c",
         sources=("tests/unit/vfs/zephyr/fake_gpio.c",
                  "src/vfs/drivers/gpio.c", "src/platform/zephyr/gpio.c"),
         only=(LINUX,),
         why="It has its own headers of Zephyr, with pins that do what the test wants. The suite vfs checks this file "
             "with the emulated pins of Zephyr."),
    Test("vfs_gpio_descriptor", "vfs/gpio_descriptor.c", sources=('src/vfs/drivers/gpio.c',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_gpio_linux", "vfs/gpio_linux.c", sources=("src/vfs/drivers/gpio.c", "src/platform/linux/gpio.c"),
         options=("CONFIG_OCRE_VFS_CONFLICT=1", "CONFIG_OCRE_VFS_GPIO_NAME_OPTIONS=1", "CONFIG_OCRE_VFS_MMIO_MAP=1",
                  "OCRE_LINUX_DEV=\"gpio-dev\"", "OCRE_LINUX_UIO=\"gpio-uio\""),
         replaces=("ioctl", "open"), only=(LINUX,), code="src/platform/linux/gpio.c"),
    Test("vfs_image", "vfs/image.c"),
    Test("vfs_messages", "vfs/messages.c", only=(LINUX,),
         code="src/platform/posix/vfs/messages.c"),
    Test("vfs_messages_memory", "vfs/messages.c", linux_sources=("src/vfs/drivers/messages_memory.c",),
         options=("MESSAGES_IN_MEMORY",)),
    Test("vfs_mmio", "vfs/mmio.c", options=('CONFIG_OCRE_VFS_MMIO=1',),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_mmio_linux", "vfs/mmio_linux.c", sources=("src/vfs/drivers/mmio.c", "src/platform/linux/mmio.c"),
         options=("CONFIG_OCRE_VFS_CONFLICT=1", "CONFIG_OCRE_VFS_GPIO_NAME_OPTIONS=1", "CONFIG_OCRE_VFS_MMIO_MAP=1",
                  "OCRE_LINUX_DEV=\"mmio-dev\"", "OCRE_LINUX_UIO=\"mmio-uio\""),
         only=(LINUX,), code="src/platform/linux/mmio.c"),
    Test("vfs_net", "vfs/net.c", replaces=('getaddrinfo', 'socket', 'setsockopt', 'bind', 'accept', 'accept4', 'connect', 'send', 'sendto', 'pthread_create'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_null", "vfs/null.c"),
    Test("vfs_pipe", "vfs/pipe.c", replaces=("fchmod", "poll"),
         only=(LINUX,), code="src/platform/posix/vfs/stream.c"),
    Test("vfs_pipe_memory", "vfs/pipe.c",
         linux_sources=("src/vfs/drivers/stream_memory.c",), options=("PIPE_IN_MEMORY",)),
    Test("vfs_protocols", "vfs/protocols.c"),
    Test("vfs_random", "vfs/random.c", replaces=("ocre_platform_random_try",)),
    Test("vfs_stream", "vfs/stream.c", only=(LINUX,),
         code="src/platform/posix/vfs/stream.c"),
    Test("vfs_stream_memory", "vfs/stream.c", linux_sources=("src/vfs/drivers/stream_memory.c",),
         options=("STREAM_IN_MEMORY",)),
    Test("vfs_timer", "vfs/timer.c", replaces=('clock_gettime', 'ocre_platform_clock_delay'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_timerfd", "vfs/timerfd.c", replaces=('clock_gettime', 'ocre_platform_clock_delay'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_timerfd_without_date", "vfs/timerfd.c", sources=('src/vfs/drivers/timer.c',), options=('OCRE_PLATFORM_CONTAINER_WITHOUT_DATE=1',), replaces=('clock_gettime', 'ocre_platform_clock_delay'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("vfs_watch", "vfs/watch.c", replaces=('poll', 'eventfd', 'zvfs_eventfd', 'pthread_create'),
         only=(LINUX,), why="Not on the boards yet. One of the next commits does this."),
    Test("worker", "common/worker_test.c"),
)
