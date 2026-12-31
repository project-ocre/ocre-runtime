/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* clang-format off */

/*
 * Where each unit test runs. All of them run on Linux. tests/system/unit.c has the ones that also run on NuttX and
 * Zephyr, in one program. Each test of ocre_add_unit_test() has to be here, or CMake fails.
 *
 * The build files read these lines too, so each one has to be complete. Check docs/contributing/tests/UnitTests.md.
 */

/* On all the systems: the name of the test, and its file */

UNIT_TEST(address, "posix-ipc/address.c")
UNIT_TEST(container_config, "ocre/container_config.c")
UNIT_TEST(container_store, "ocre/container_store.c")
UNIT_TEST(detach_keys, "ocre/detach_keys.c")
UNIT_TEST(error, "ocre/error.c")
UNIT_TEST(key, "posix-ipc/key.c")
UNIT_TEST(line, "ocre/line.c")
UNIT_TEST(log_buffer, "ocre/log_buffer.c")
UNIT_TEST(oci_documents, "ocre/oci/documents.c")
UNIT_TEST(oci_files, "ocre/oci/files.c")
UNIT_TEST(oci_firmware_keys, "ocre/oci/firmware_keys.c")
UNIT_TEST(oci_image_names, "ocre/oci/image_names.c")
UNIT_TEST(oci_images, "ocre/oci/images.c")
UNIT_TEST(oci_info, "ocre/oci/info.c")
UNIT_TEST(oci_json, "ocre/oci/json.c")
UNIT_TEST(oci_layers, "ocre/oci/layers.c")
UNIT_TEST(oci_names, "ocre/oci/names.c")
UNIT_TEST(oci_only_signed_images, "ocre/oci/only_signed_images.c")
UNIT_TEST(oci_requirements, "ocre/oci/requirements.c")
UNIT_TEST(oci_settings, "ocre/oci/settings.c")
UNIT_TEST(oci_signatures, "ocre/oci/signatures.c")
UNIT_TEST(oci_store, "ocre/oci/store.c")
UNIT_TEST(oci_tar, "ocre/oci/tar.c")
UNIT_TEST(protocol, "posix-ipc/protocol.c")
UNIT_TEST(proxy, "platform/proxy.c")
UNIT_TEST(remote_none, "posix-ipc/remote_none.c")
UNIT_TEST(restart, "ocre/restart.c")
UNIT_TEST(storage, "ocre/storage.c")
UNIT_TEST(tls_none, "platform/tls_none.c")
UNIT_TEST(vfs_image, "vfs/image.c")
UNIT_TEST(vfs_messages_memory, "vfs/messages.c")
UNIT_TEST(vfs_null, "vfs/null.c")
UNIT_TEST(vfs_pipe_memory, "vfs/pipe.c")
UNIT_TEST(vfs_protocols, "vfs/protocols.c")
UNIT_TEST(vfs_random, "vfs/random.c")
UNIT_TEST(vfs_stream_memory, "vfs/stream.c")
UNIT_TEST(worker, "common/worker_test.c")

/* Files that these tests read, with read_repository_file(). The firmware has them. */

UNIT_TEST_DATA("docs/how-it-works/ControlProtocol.md")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/buildx-gzip.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/buildx-zstd.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/buildx.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/docker.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/needs.txt")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/ocre-image-artifact.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/ocre-image-gzip.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/ocre-image-platforms.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/ocre-image.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/other.pem")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/podman-gzip.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/podman.tar.gz")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/references.txt")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/signatures.txt")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/small.pem")
UNIT_TEST_DATA("tests/unit/ocre/oci/data/trusted.pem")

/* Functions that the linker replaces in the whole firmware, for all the tests: check fail_alloc.h and fake_runtime.c */

UNIT_TEST_WRAP_ALL(malloc)
UNIT_TEST_WRAP_ALL(calloc)
UNIT_TEST_WRAP_ALL(realloc)
UNIT_TEST_WRAP_ALL(strdup)
UNIT_TEST_WRAP_ALL(ocre_wamr_vtable)

/* And the ones that a test replaces. Each of them also needs a line in board_wrap.c and board_test.h, so that several
 * tests can have the same one. */

UNIT_TEST_WRAP(container_store, readdir)
UNIT_TEST_WRAP(error, pthread_create)
UNIT_TEST_WRAP(oci_layers, ocre_platform_sha256_create)
UNIT_TEST_WRAP(oci_layers, ocre_platform_sha256_finish)
UNIT_TEST_WRAP(oci_layers, ocre_platform_sha256_update)
UNIT_TEST_WRAP(oci_signatures, ocre_platform_ecdsa_check_key)
UNIT_TEST_WRAP(oci_signatures, ocre_platform_ecdsa_hash)
UNIT_TEST_WRAP(oci_signatures, ocre_platform_ecdsa_verify)
UNIT_TEST_WRAP(oci_store, readdir)
UNIT_TEST_WRAP(vfs_random, ocre_platform_random_try)

/* The same for the system calls. NuttX already replaces them, to handle its signals, so it needs another way. */

UNIT_TEST_WRAP_CALL(container_store, fsync)
UNIT_TEST_WRAP_CALL(container_store, rename)
UNIT_TEST_WRAP_CALL(oci_image_names, write)

/* The lock of Zephyr, which is not in the other firmware */

UNIT_TEST_ZEPHYR(lock_zephyr, "platform/lock_zephyr.c")

/* This needs pipe2(), and Zephyr has no pipes */

UNIT_TEST_NUTTX(channel, "posix-ipc/channel.c")

/* Only on Linux. The system tests check the same code on the boards, together with the rest of the firmware. */

/* The boards have the code of these tests too, or the code is for them, so this is work that is still to do. Most of
 * them replace functions of the system, and each of these needs a line in board_wrap.c. Some build a part of Ocre again
 * with other options, so its functions need other names, as in oci/firmware_keys.c. And many use pipes, symbolic links,
 * other programs, or more memory than a board has. */

UNIT_TEST_ONLY_LINUX(bridge)
UNIT_TEST_ONLY_LINUX(client_error)
UNIT_TEST_ONLY_LINUX(container)
UNIT_TEST_ONLY_LINUX(container_files)
UNIT_TEST_ONLY_LINUX(container_input)
UNIT_TEST_ONLY_LINUX(container_log)
UNIT_TEST_ONLY_LINUX(container_restart)
UNIT_TEST_ONLY_LINUX(context)
UNIT_TEST_ONLY_LINUX(download_zephyr)
UNIT_TEST_ONLY_LINUX(download_zephyr_https)
UNIT_TEST_ONLY_LINUX(execute)
UNIT_TEST_ONLY_LINUX(file_alloc_read)
UNIT_TEST_ONLY_LINUX(images)
UNIT_TEST_ONLY_LINUX(keep_containers)
UNIT_TEST_ONLY_LINUX(library)
UNIT_TEST_ONLY_LINUX(oci_load)
UNIT_TEST_ONLY_LINUX(oci_save)
UNIT_TEST_ONLY_LINUX(oci_only_p384)
UNIT_TEST_ONLY_LINUX(oci_only_p521)
UNIT_TEST_ONLY_LINUX(oci_without_gzip)
UNIT_TEST_ONLY_LINUX(oci_without_signatures)
UNIT_TEST_ONLY_LINUX(pull)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_arch)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_calculated)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_pool)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_random)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_seed)
UNIT_TEST_ONLY_LINUX(random_try_nuttx_test)
UNIT_TEST_ONLY_LINUX(random_try_zephyr_hardware)
UNIT_TEST_ONLY_LINUX(random_try_zephyr_simulator)
UNIT_TEST_ONLY_LINUX(random_try_zephyr_test)
UNIT_TEST_ONLY_LINUX(random_try_zephyr_timer)
UNIT_TEST_ONLY_LINUX(registry)
UNIT_TEST_ONLY_LINUX(remote)
UNIT_TEST_ONLY_LINUX(shell)
UNIT_TEST_ONLY_LINUX(terminal_signals)
UNIT_TEST_ONLY_LINUX(tls)
UNIT_TEST_ONLY_LINUX(transport)
UNIT_TEST_ONLY_LINUX(util)
UNIT_TEST_ONLY_LINUX(vfs)
UNIT_TEST_ONLY_LINUX(vfs_bind)
UNIT_TEST_ONLY_LINUX(vfs_gpio)
UNIT_TEST_ONLY_LINUX(vfs_gpio_descriptor)
UNIT_TEST_ONLY_LINUX(vfs_mmio)
UNIT_TEST_ONLY_LINUX(vfs_net)
UNIT_TEST_ONLY_LINUX(vfs_timer)
UNIT_TEST_ONLY_LINUX(vfs_timerfd)
UNIT_TEST_ONLY_LINUX(vfs_timerfd_without_date)
UNIT_TEST_ONLY_LINUX(vfs_watch)

/* The code under test is only for Linux, or for its programs with several processes: no build for NuttX or Zephyr has
 * the file */

UNIT_TEST_ONLY_LINUX(download)
UNIT_TEST_ONLY_LINUX(file_mmap)
UNIT_TEST_ONLY_LINUX(output)
UNIT_TEST_ONLY_LINUX(pid_file)
UNIT_TEST_ONLY_LINUX(process)
UNIT_TEST_ONLY_LINUX(random_try)
UNIT_TEST_ONLY_LINUX(server)
UNIT_TEST_ONLY_LINUX(shared_heap)
UNIT_TEST_ONLY_LINUX(store)
UNIT_TEST_ONLY_LINUX(user_directory)
UNIT_TEST_ONLY_LINUX(vfs_gpio_linux)
UNIT_TEST_ONLY_LINUX(vfs_messages)
UNIT_TEST_ONLY_LINUX(vfs_mmio_linux)
UNIT_TEST_ONLY_LINUX(vfs_pipe)
UNIT_TEST_ONLY_LINUX(vfs_stream)

/* It starts a process for each user, to see which daemons the client trusts. A board has no users. */

UNIT_TEST_ONLY_LINUX(system_socket)

/* It makes OpenSSL fail, which only Linux uses. The suite "lib" of the system tests checks the same signatures with the
 * library of each board. */

UNIT_TEST_ONLY_LINUX(oci_ecdsa)

/* An alternative that no system uses */

UNIT_TEST_ONLY_LINUX(file_alloc_fread)
