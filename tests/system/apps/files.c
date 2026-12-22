/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by the file tests of container.c. It calls WASI directly, without the C library, so it stays small
 * and each call reaches the runtime as it is written here.
 *
 * Without arguments, it uses the directory mounted at /data, and the root directory if it has the filesystem
 * capability. The exit code has a bit set for each step that failed (see enum step).
 *
 * With one argument, it creates ready.txt in its root directory, waits until the test writes "go" in go.txt there, and
 * then creates late.txt. It reads the content because some versions of the runtime open files that do not exist.
 * It gives up waiting after a few seconds, which can only happen if another container changed what its root
 * directory is.
 *
 * Build it with the WASI SDK, and update files_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -Wl,--no-entry -Wl,--export=_start \
 *       -Wl,--strip-all -o files.wasm files.c
 *   xxd -i files.wasm
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct buffer {
	const void *buf;
	uint32_t len;
};

struct dir_prestat {
	uint8_t tag;
	uint32_t name_len;
};

IMPORT(args_sizes_get) int32_t args_sizes_get(uint32_t *argc, uint32_t *size);
IMPORT(fd_prestat_get) int32_t fd_prestat_get(int32_t fd, struct dir_prestat *prestat);
IMPORT(fd_prestat_dir_name) int32_t fd_prestat_dir_name(int32_t fd, char *path, uint32_t len);
IMPORT(fd_fdstat_get) int32_t fd_fdstat_get(int32_t fd, uint64_t stat[3]);
IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(path_create_directory) int32_t path_create_directory(int32_t fd, const char *path, uint32_t path_len);
IMPORT(fd_read) int32_t fd_read(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_seek) int32_t fd_seek(int32_t fd, int64_t offset, uint32_t whence, uint64_t *position);
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(poll_oneoff) int32_t poll_oneoff(const void *in, void *out, uint32_t count, uint32_t *events);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define O_CREAT	     1
#define O_DIRECTORY  2
#define O_TRUNC	     8
#define SEEK_CUR     1

/* fd_datasync, fd_write, fd_allocate and fd_filestat_set_size */
#define WRITE_RIGHTS 0x400141ULL

enum step {
	READ_MOUNT = 1,	  /* Read /data/in.txt, which must contain "ping" */
	WRITE_MOUNT = 2,  /* Write "pong" to /data/out.txt */
	POSITION = 4,	  /* The position in /data/out.txt is 4 after writing */
	MKDIR_MOUNT = 8,  /* Create /data/sub */
	OPEN_IN_SUB = 16, /* Create f.txt relative to the opened /data/sub */
	WRITE_ROOT = 32,  /* Create /root.txt, only with the filesystem capability */
	LATE = 64,	  /* Create /late.txt, in the second mode */
	GO = 128,	  /* Find /go.txt, in the second mode */
	SLEEP = 256,	  /* Wait, in the second mode */
	READY = 512,	  /* Create /ready.txt, in the second mode */
};

static uint32_t length(const char *s)
{
	uint32_t n = 0;

	while (s[n]) {
		n++;
	}

	return n;
}

static int same(const char *a, const char *b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		if (a[i] != b[i]) {
			return 0;
		}
	}

	return 1;
}

/* Returns the preopened directory called name, or -1 */

static int32_t preopened(const char *name)
{
	char buffer[16];

	for (int32_t fd = 3; fd < 16; fd++) {
		struct dir_prestat prestat;

		if (fd_prestat_get(fd, &prestat)) {
			return -1;
		}

		if (prestat.tag == 0 && prestat.name_len == length(name) && prestat.name_len <= sizeof(buffer) &&
		    !fd_prestat_dir_name(fd, buffer, prestat.name_len) && same(buffer, name, prestat.name_len)) {
			return fd;
		}
	}

	return -1;
}

/* Asks for the rights that files opened in the directory can have, like the C library does. A directory is opened
 * without the rights to write. */

static int32_t open_at(int32_t dir, const char *path, uint32_t oflags)
{
	uint64_t stat[3];
	int32_t fd;

	if (fd_fdstat_get(dir, stat)) {
		return -1;
	}

	uint64_t rights = oflags & O_DIRECTORY ? stat[2] & ~WRITE_RIGHTS : stat[2];

	if (path_open(dir, 0, path, length(path), oflags, rights, stat[2], 0, &fd)) {
		return -1;
	}

	return fd;
}

static int create(int32_t dir, const char *path)
{
	int32_t fd = open_at(dir, path, O_CREAT | O_TRUNC);

	if (fd < 0) {
		return -1;
	}

	fd_close(fd);

	return 0;
}

static int sleep_ms(uint32_t ms)
{
	/* A subscription to the monotonic clock, and room for the event */

	uint64_t subscription[6] = {0, 0, 1, (uint64_t)ms * 1000000, 0, 0};
	uint64_t event[4];
	uint32_t events;

	return poll_oneoff(subscription, event, 1, &events) || events != 1;
}

static int32_t late(void)
{
	int32_t root = preopened("/");
	int32_t result = GO;

	if (root < 0) {
		return READY | GO | LATE;
	}

	if (create(root, "ready.txt")) {
		return READY;
	}

	for (int i = 0; i < 1000; i++) {
		int32_t fd = open_at(root, "go.txt", 0);

		if (fd >= 0) {
			char buffer[2];
			struct buffer in = {buffer, sizeof(buffer)};
			uint32_t n = 0;
			int go = !fd_read(fd, &in, 1, &n) && n == 2 && same(buffer, "go", 2);

			fd_close(fd);

			if (go) {
				result = 0;
				break;
			}
		}

		if (sleep_ms(5)) {
			result |= SLEEP;
			break;
		}
	}

	if (create(root, "late.txt")) {
		result |= LATE;
	}

	return result;
}

static int32_t files(void)
{
	int32_t result = 0;
	int32_t data = preopened("/data");
	int32_t root = preopened("/");
	char buffer[4];
	uint32_t n;

	int32_t fd = open_at(data, "in.txt", 0);
	struct buffer in = {buffer, sizeof(buffer)};

	if (fd < 0 || fd_read(fd, &in, 1, &n) || n != 4 || !same(buffer, "ping", 4)) {
		result |= READ_MOUNT;
	}

	if (fd >= 0) {
		fd_close(fd);
	}

	fd = open_at(data, "out.txt", O_CREAT | O_TRUNC);
	struct buffer out = {"pong", 4};
	uint64_t position = 0;

	if (fd < 0 || fd_write(fd, &out, 1, &n) || n != 4) {
		result |= WRITE_MOUNT;
	}

	if (fd < 0 || fd_seek(fd, 0, SEEK_CUR, &position) || position != 4) {
		result |= POSITION;
	}

	if (fd >= 0) {
		fd_close(fd);
	}

	if (data < 0 || path_create_directory(data, "sub", 3)) {
		result |= MKDIR_MOUNT;
	}

	int32_t sub = open_at(data, "sub", O_DIRECTORY);

	if (sub < 0 || create(sub, "f.txt")) {
		result |= OPEN_IN_SUB;
	}

	if (sub >= 0) {
		fd_close(sub);
	}

	if (root >= 0 && create(root, "root.txt")) {
		result |= WRITE_ROOT;
	}

	return result;
}

void _start(void)
{
	uint32_t argc = 0, size;

	args_sizes_get(&argc, &size);

	proc_exit(argc > 1 ? late() : files());
}
