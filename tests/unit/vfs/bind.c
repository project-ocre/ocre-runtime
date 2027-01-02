/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver bind, with files and devices of Linux. The runtime engine serves the directories, so they are not here. */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifndef __ZEPHYR__
#include <termios.h>
#endif
#include <time.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/at.h>

#include "fail_alloc.h"
#include "files.h"
#include "mounted.h"
#include "skipped.h"
#include "worker.h"

/* On NuttX, this is a driver, so it cannot be in a file system */
#ifdef __NuttX__
#define FIFO	       "/dev/unit-fifo"
#define MADE_BY_SYSTEM "/proc/uptime"
#else
#define FIFO	       tmp_path("fifo")
#define MADE_BY_SYSTEM "/proc/loadavg"
#endif

#define READ_WRITE (OCRE_VFS_READ | OCRE_VFS_WRITE)

static bool test_runs;
static int fail_fstat; /* The calls until one fails */
static int fail_open;  /* The error of each one */
static int fail_seek;
static int fail_sync;
static int syncs; /* How many times the driver saved a file */

int __real_fstat(int fd, struct stat *st);
int __real_fsync(int fd);
int __real_open(const char *path, int flags, ...);
int __real_openat(int dir, const char *path, int flags, ...);
off_t __real_lseek(int fd, off_t offset, int whence);

int __wrap_fstat(int fd, struct stat *st)
{
	if (fail_fstat && !--fail_fstat) {
		errno = EIO;
		return -1;
	}

	return __real_fstat(fd, st);
}

/* The flags of the last file that was opened, without its directories */
static int open_flags;

/* A system without symbolic links does not need openat() */
int __wrap_open(const char *path, int flags, ...)
{
	va_list args;

	va_start(args, flags);
	const mode_t mode = flags & O_CREAT ? va_arg(args, mode_t) : 0;
	va_end(args);

#ifndef O_PATH
	open_flags = flags;

	if (fail_open) {
		errno = fail_open;
		return -1;
	}
#endif

	return __real_open(path, flags, mode);
}

int __wrap_openat(int dir, const char *path, int flags, ...)
{
#ifdef O_PATH
	open_flags = flags & O_PATH ? open_flags : flags;

	/* Not for the directories of the path */

	if (fail_open && !(flags & O_PATH)) {
		errno = fail_open;
		return -1;
	}

	/* The driver never creates files, and never follows links. On the boards, others use this function too. */

	if (test_runs) {
		TEST_ASSERT_FALSE(flags & O_CREAT);
		TEST_ASSERT_TRUE(flags & O_NOFOLLOW);
	}
#endif

	return __real_openat(dir, path, flags);
}

off_t __wrap_lseek(int fd, off_t offset, int whence)
{
	if (fail_seek) {
		errno = EIO;
		return -1;
	}

	return __real_lseek(fd, offset, whence);
}

int __wrap_fsync(int fd)
{
	syncs++;

	if (fail_sync) {
		errno = EIO;
		return -1;
	}

	return __real_fsync(fd);
}

static int fds_before;

void setUp(void)
{
	tmp_dir_create();
	tmp_write("data", "0123456789", 10);
	fds_before = count_open_fds();
	test_runs = true;
}

void tearDown(void)
{
	test_runs = false;
	fail_alloc_stop();
	fail_fstat = fail_open = fail_seek = fail_sync = syncs = 0;
	mounted_destroy();

	for (int i = 0; i < 500 && count_open_fds() != fds_before; i++) {
		usleep(10000);
	}

	/* After a test that failed, an assertion ends this function */

	const int fds_after = count_open_fds();

	tmp_dir_remove();
	TEST_ASSERT_EQUAL_INT(fds_before, fds_after);
}

static bool mount_path(const char *path, const char *more)
{
	char device[256];

	snprintf(device, sizeof(device), "bind,src=%s%s", path, more);

	return mounted_create(device);
}

static void assert_content(const char *expected)
{
	char buffer[64] = "";
	int fd = open(tmp_path("data"), O_RDONLY);

	TEST_ASSERT_EQUAL_INT(strlen(expected), read(fd, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING(expected, buffer);
	close(fd);
}

static void test_options(void)
{
	static const char *const invalid[] = {
		"bind", "bind,ro", "bind,src", "bind,src=", "bind,src=tmp", "bind,src=/tmp,ro=1", "bind,src=/tmp,rw",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}

	/* It has to exist, and be a file, a directory or a character device */

	TEST_ASSERT_FALSE(mount_path(tmp_path("missing"), ""));
#ifndef __ZEPHYR__
	/* Zephyr has no pipes with a name */

	TEST_ASSERT_EQUAL_INT(0, mkfifo(FIFO, 0600));
	TEST_ASSERT_FALSE(mount_path(FIFO, ""));
	TEST_ASSERT_EQUAL_INT(0, unlink(FIFO));
#endif

	/* After the text, the options, the path and the list of mounts */

	char device[128];

	snprintf(device, sizeof(device), "bind,src=%s", tmp_path("data"));
	fail_alloc_start(5);
	TEST_ASSERT_FALSE(mounted_create(device));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

/* What somebody else sees while the file is still open. Compare the systems in docs/using/vfs/drivers/bind.md. */
static void assert_written(struct ocre_vfs_file *file, const char *expected)
{
#ifdef __ZEPHYR__
	/* With littlefs, they only see what was saved */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_sync(file));
	syncs = 0;
#else
	(void)file;
#endif
	assert_content(expected);
}

static void test_directory(void)
{
	for (int i = 0; i < 2; i++) {
		const char *path;
		bool read_only = !i;

		TEST_ASSERT_TRUE(mount_path(tmp_dir, i ? ",ro" : ""));
		TEST_ASSERT_EQUAL_STRING(tmp_dir, ocre_vfs_directory(mounted_vfs, 0, &path, &read_only));
		TEST_ASSERT_EQUAL_STRING(MOUNTED_PATH, path);
		TEST_ASSERT_EQUAL_INT(i, read_only);
		mounted_destroy();
	}
}

static void test_read_write(void)
{
	char buffer[16] = "";
	int64_t timeout;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ""));

	struct ocre_vfs_file *file = mounted_file(READ_WRITE, false);

	/* Only the offset counts, and not what was read before */

	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_read(file, buffer, 3, 4, false, NULL));
	TEST_ASSERT_EQUAL_STRING("456", buffer);
	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_read(file, buffer, 3, 0, false, NULL));
	TEST_ASSERT_EQUAL_STRING("012", buffer);
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, buffer, 3, 9, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, 3, 10, false, NULL));
	TEST_ASSERT_EQUAL_INT(2, ocre_vfs_write(file, "ab", 2, 9, false, NULL));
	assert_written(file, "012345678ab");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_truncate(file, 4));
	assert_written(file, "0123");
	TEST_ASSERT_EQUAL_INT(READ_WRITE, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_TRUE(timeout == OCRE_VFS_FOREVER);

	/* These do not exist in the host */

	TEST_ASSERT_EQUAL_INT(-EFBIG, ocre_vfs_read(file, buffer, 1, UINT64_C(1) << 63, false, NULL));
	TEST_ASSERT_EQUAL_INT(-EFBIG, ocre_vfs_write(file, buffer, 1, UINT64_C(1) << 63, false, NULL));
	TEST_ASSERT_EQUAL_INT(-EFBIG, ocre_vfs_truncate(file, UINT64_MAX));

	fail_seek = 1;
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_read(file, buffer, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_write(file, "x", 1, 0, false, NULL));
	fail_seek = 0;

	/* fsync() of the container is the one of the host */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_sync(file));
	TEST_ASSERT_EQUAL_INT(1, syncs);
	fail_sync = 1;
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_sync(file));
	TEST_ASSERT_EQUAL_INT(2, syncs);
	ocre_vfs_close(file);
}

static void test_open_flags(void)
{
	struct ocre_vfs_file *file;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ""));
	ocre_vfs_close(mounted_file(OCRE_VFS_READ | OCRE_VFS_CREATE, false));
	assert_content("0123456789");

	/* With O_APPEND of the host, the offset does not count */

	file = mounted_file(OCRE_VFS_WRITE | OCRE_VFS_APPEND, false);
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "+"));
	assert_written(file, "0123456789+");
	ocre_vfs_close(file);

	/* The file becomes empty, but it is not open for writing */

	file = mounted_file(OCRE_VFS_READ | OCRE_VFS_TRUNC, false);
	TEST_ASSERT_EQUAL_INT(O_RDWR | O_TRUNC, open_flags & (O_ACCMODE | O_TRUNC));
	assert_written(file, "");
	TEST_ASSERT_EQUAL_INT(-EBADF, mounted_write(file, "x"));
	ocre_vfs_close(file);

	file = mounted_file(OCRE_VFS_WRITE, false);
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "+"));
	ocre_vfs_close(file);
	ocre_vfs_close(mounted_file(OCRE_VFS_WRITE | OCRE_VFS_TRUNC, false));
	assert_content("");
}

static void test_read_only(void)
{
	struct ocre_vfs_file *file;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ",ro"));
	TEST_ASSERT_EQUAL_INT(-EROFS, mounted_open(OCRE_VFS_WRITE, false, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, mounted_open(READ_WRITE, false, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, mounted_open(OCRE_VFS_READ | OCRE_VFS_TRUNC, false, &file));

	file = mounted_file(OCRE_VFS_READ, false);
	mounted_expect(file, "0123456789");
	TEST_ASSERT_EQUAL_INT(-EBADF, mounted_write(file, "x"));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_truncate(file, 0));
	ocre_vfs_close(file);
	assert_content("0123456789");
}

static void test_stat(void)
{
	struct ocre_vfs_stat st;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ""));
#ifndef __ZEPHYR__ /* It has no utimensat(), and its file systems do not give a time */
	const struct timespec times[2] = {{.tv_sec = 5}, {.tv_sec = 1000000000, .tv_nsec = 7}};

	TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, tmp_path("data"), times, 0));
#endif
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 10);
#ifndef __ZEPHYR__
	TEST_ASSERT_TRUE(st.mtime == UINT64_C(1000000000000000007));
#endif
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 10);
	fail_fstat = 1;
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_file_stat(file, &st));
	fail_seek = 1;
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 10);
	fail_seek = 0;
	ocre_vfs_close(file);

#ifndef __ZEPHYR__
	/* The system makes this file when somebody reads it. It has no size, and no end to go to. */

	char byte;

	mounted_destroy();
	TEST_ASSERT_TRUE(mount_path(MADE_BY_SYSTEM, ",ro"));
	file = mounted_file(OCRE_VFS_READ, false);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 0);
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	ocre_vfs_close(file);
#endif
}

/* The host can do anything with the file after the container was created */

static void test_replaced(void)
{
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ""));

	struct ocre_vfs_file *old = mounted_file(OCRE_VFS_READ, false);

	tmp_write("other", "new", 3);
	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("other"), tmp_path("data")));
	file = mounted_file(OCRE_VFS_READ, false);
	mounted_expect(file, "new");
	mounted_expect(old, "0123456789");
	ocre_vfs_close(file);
	ocre_vfs_close(old);

	unlink(tmp_path("data"));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_open(READ_WRITE | OCRE_VFS_CREATE, false, &file));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_stat("", &st));

	tmp_mkdir("data");
	TEST_ASSERT_EQUAL_INT(-EISDIR, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_EQUAL_INT(-EISDIR, mounted_open(OCRE_VFS_WRITE, false, &file));

	rmdir(tmp_path("data"));

#ifndef OCRE_TEST_BOARD_DIRECTORY
	/* It does not wait for somebody who writes to it. On NuttX, a FIFO cannot be at this place, and Zephyr has
	 * none. */

	TEST_ASSERT_EQUAL_INT(0, mkfifo(tmp_path("data"), 0600));
	TEST_ASSERT_EQUAL_INT(-EINVAL, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_EQUAL_INT(-EINVAL, mounted_stat("", &st));
#endif
}

/* Links are followed when it is mounted, and not after that. If not, a container that can write in the directory could
 * put one there, to get any file of the host. */

#ifndef __ZEPHYR__
static void test_links(void)
{
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;

	tmp_mkdir("dir");
	tmp_write("dir/data", "good", 4);
	tmp_mkdir("secret");
	tmp_write("secret/data", "secret", 6);
	TEST_ASSERT_TRUE(tmp_symlink("dir", "link"));
	TEST_ASSERT_TRUE(tmp_symlink("data", "dir/link"));

	/* In the last part, and in the middle */

	static const char *const sources[] = {"dir/link", "link/data", "link/link"};

	for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
		TEST_ASSERT_TRUE_MESSAGE(mount_path(tmp_path(sources[i]), ""), sources[i]);
		file = mounted_file(OCRE_VFS_READ, false);
		mounted_expect(file, "good");
		ocre_vfs_close(file);
		mounted_destroy();
	}

	/* The link leads to something else now. The mount does not. */

	TEST_ASSERT_TRUE(mount_path(tmp_path("link/data"), ""));
	unlink(tmp_path("link"));
	TEST_ASSERT_TRUE(tmp_symlink("secret", "link"));
	file = mounted_file(OCRE_VFS_READ, false);
	mounted_expect(file, "good");
	ocre_vfs_close(file);

	/* The file is replaced by a link */

	unlink(tmp_path("dir/data"));
	TEST_ASSERT_TRUE(tmp_symlink("../secret/data", "dir/data"));
	TEST_ASSERT_EQUAL_INT(-ELOOP, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_EQUAL_INT(-ELOOP, mounted_open(OCRE_VFS_WRITE | OCRE_VFS_TRUNC, false, &file));
	TEST_ASSERT_TRUE(mounted_stat("", &st) < 0);

#ifndef __NuttX__
	/* And its directory. This is still open for NuttX. */

	unlink(tmp_path("dir/data"));
	unlink(tmp_path("dir/link"));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("dir")));
	TEST_ASSERT_TRUE(tmp_symlink("secret", "dir"));
	TEST_ASSERT_TRUE(mounted_open(OCRE_VFS_READ, false, &file) < 0);
	TEST_ASSERT_TRUE(mounted_stat("", &st) < 0);
#endif

	/* A link to nothing, and one to itself */

	mounted_destroy();
	TEST_ASSERT_TRUE(tmp_symlink("missing", "nothing"));
	TEST_ASSERT_FALSE(mount_path(tmp_path("nothing"), ""));
	TEST_ASSERT_TRUE(tmp_symlink("loop", "loop"));
	TEST_ASSERT_FALSE(mount_path(tmp_path("loop"), ""));
	assert_content("0123456789");
}
#else
SKIPPED_TEST(test_links, "Zephyr has no symbolic links")
#endif

static void test_open_fails(void)
{
	struct ocre_vfs_file *file;

	TEST_ASSERT_TRUE(mount_path(tmp_path("data"), ""));
	fail_alloc_start(3);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	fail_open = EACCES;
	TEST_ASSERT_EQUAL_INT(-EACCES, mounted_open(OCRE_VFS_READ, false, &file));

	/* There is nothing below a file */

	fail_open = 0;
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_open_path("x", OCRE_VFS_READ, false, &file));

	/* This one would mean to wait */

	fail_open = EAGAIN;
	TEST_ASSERT_EQUAL_INT(-EBUSY, mounted_open(OCRE_VFS_READ, false, &file));
	fail_open = 0;
	fail_fstat = 1;
	TEST_ASSERT_EQUAL_INT(-EIO, mounted_open(OCRE_VFS_READ, false, &file));
}

#ifndef __ZEPHYR__
static int read_one(void *file)
{
	char buffer[16];

	return (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
}

static void test_device(void)
{
	struct ocre_vfs_stat st;
	struct termios settings;
	struct worker worker;
	int64_t timeout;
	char buffer[8] = "";

	int master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, master);
	TEST_ASSERT_TRUE(!grantpt(master) && !unlockpt(master) && !tcgetattr(master, &settings));
	cfmakeraw(&settings);
	TEST_ASSERT_EQUAL_INT(0, tcsetattr(master, TCSANOW, &settings));
	TEST_ASSERT_TRUE(mount_path(ptsname(master), ""));
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st.type);

	struct ocre_vfs_file *file = mounted_file(READ_WRITE, false);

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_CHARACTER_DEVICE && !st.size);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_truncate(file, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_sync(file));
	TEST_ASSERT_EQUAL_INT(0, syncs);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, 1, 0, true, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));

	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(4, write(master, "ping", 4));
	TEST_ASSERT_EQUAL_INT(4, worker_join(&worker));

	/* The offset does not matter */

	TEST_ASSERT_EQUAL_INT(4, ocre_vfs_write(file, "pong", 4, UINT64_C(1) << 63, false, NULL));
	TEST_ASSERT_EQUAL_INT(4, read(master, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_STRING("pong", buffer);

	/* The other side is gone. This is the end of the file, and not an error. */

	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	close(master);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(READ_WRITE | OCRE_VFS_HANGUP, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_write(file, "x", 1, 0, false, NULL));
	ocre_vfs_close(file);
}
#else
SKIPPED_TEST(test_device, "The devices of Zephyr are not files")
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_directory);
	RUN_TEST(test_read_write);
	RUN_TEST(test_open_flags);
	RUN_TEST(test_read_only);
	RUN_TEST(test_stat);
	RUN_TEST(test_replaced);
	RUN_TEST(test_links);
	RUN_TEST(test_open_fails);
	RUN_TEST(test_device);

	return UNITY_END();
}
