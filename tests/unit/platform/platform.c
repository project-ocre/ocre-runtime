/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Functions that each platform has to provide, as defined in docs/how-it-works/Platform.md. This is built once for each
 * implementation of ocre_platform_load_file().
 */

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/file.h>
#include <ocre/platform/free_space.h>
#include <ocre/platform/rename.h>
#include <ocre/platform/lstat.h>
#include <ocre/platform/random.h>
#include <ocre/platform/memory.h>

#include "fail_alloc.h"
#include "files.h"
#include "skipped.h"

/* The boards have less memory. They also have no mmap(), so the pages are not important there. */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define LARGE	   (48 * 1024 + 3)
#define MANY_READS (20 * 1024 + 3)
#define PARTS	   (32 * 1024 + 7)
#define OFFSETS	   0, 1, 512, 4095, 4096, 4097, 8192, 17000
#define SIZES	   0, 1, 511, 4096, 9000
#else
#define LARGE	   (5 * 1024 * 1024 + 3)
#define MANY_READS (64 * 1024 + 3)
#define PARTS	   (200 * 1024 + 7)
#define OFFSETS	   0, 1, 512, 4095, 4096, 4097, 65536, 70000
#define SIZES	   0, 1, 511, 4096, 20000
#endif

/* The system gives a part of what a read asks for, as a slow disk or a signal can do */
static bool short_reads;

ssize_t __real_read(int fd, void *buffer, size_t size);

ssize_t __wrap_read(int fd, void *buffer, size_t size)
{
	return __real_read(fd, buffer, short_reads && size > 1000 ? 1000 : size);
}

/* 0 to really reserve the space */
static int reserve_error;

#ifndef __ZEPHYR__
int __real_fallocate(int fd, int mode, off_t offset, off_t size);
int __wrap_fallocate(int fd, int mode, off_t offset, off_t size);

int __wrap_fallocate(int fd, int mode, off_t offset, off_t size)
{
	if (reserve_error) {
		errno = reserve_error;
		return -1;
	}

	return __real_fallocate(fd, mode, offset, size);
}
#endif

void setUp(void)
{
	tmp_dir_create();
	short_reads = false;
	reserve_error = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	tmp_dir_remove();
}

static void check_load(size_t size)
{
	uint8_t *data = malloc(size);
	TEST_ASSERT_NOT_NULL(data);

	for (size_t i = 0; i < size; i++) {
		data[i] = (uint8_t)(i * 31 + i / 251);
	}

	tmp_write("file", data, size);

	int fds = count_open_fds();
	size_t loaded_size = 0;
	void *loaded = ocre_platform_load_file(tmp_path("file"), 0, &loaded_size);

	TEST_ASSERT_NOT_NULL(loaded);
	TEST_ASSERT_EQUAL_size_t(size, loaded_size);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data, loaded, size));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(loaded, loaded_size));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

	free(data);
}

static void test_load_file(void)
{
	check_load(1);
	check_load(4095);
	check_load(4096);
	check_load(4097);
}

static void test_load_large_file(void)
{
	check_load(LARGE);
}

static void test_load_file_in_parts(void)
{
	short_reads = true;
	check_load(999);
	check_load(1001);
	check_load(MANY_READS);
}

/* A program is a part of the tar file of its layer. A mapping can only begin at a page, and these do not. */

static void check_load_part(const uint8_t *data, size_t file_size, uint64_t offset, size_t size)
{
	int fds = count_open_fds();
	size_t loaded_size = size;
	uint8_t *loaded = ocre_platform_load_file(tmp_path("file"), offset, &loaded_size);

	TEST_ASSERT_NOT_NULL(loaded);
	TEST_ASSERT_EQUAL_size_t(size ? size : file_size - offset, loaded_size);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data + offset, loaded, loaded_size));

	/* All of it can be written, up to the last byte */

	loaded[0] ^= 1;
	loaded[loaded_size - 1] ^= 1;
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(loaded, loaded_size));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_load_part(void)
{
	static const size_t offsets[] = {OFFSETS};
	static const size_t sizes[] = {SIZES};
	const size_t size = PARTS;
	uint8_t *data = malloc(size);

	TEST_ASSERT_NOT_NULL(data);

	for (size_t i = 0; i < size; i++) {
		data[i] = (uint8_t)(i * 31 + i / 251);
	}

	tmp_write("file", data, size);

	for (int i = 0; i < 2; i++) {
		for (size_t j = 0; j < sizeof(offsets) / sizeof(offsets[0]); j++) {
			for (size_t k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
				check_load_part(data, size, offsets[j], sizes[k]);
			}
		}

		check_load_part(data, size, size - 1, 0);
		check_load_part(data, size, size - 100, 100);
		short_reads = true;
	}

	free(data);
}

/* Behind the end of the file there is nothing. A mapping of it would end the program at the first access. */

static void test_load_part_outside(void)
{
	static const struct {
		uint64_t offset;
		size_t size;
	} parts[] = {{3, 0}, {3, 1}, {4, 0}, {0, 4}, {2, 2}, {1, SIZE_MAX}, {UINT64_MAX, 1}, {UINT64_MAX, 0}};
	int fds = count_open_fds();

	tmp_write("file", "abc", 3);

	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		size_t size = parts[i].size;

		errno = 0;
		TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("file"), parts[i].offset, &size));
		TEST_ASSERT_EQUAL_INT(EINVAL, errno);
	}

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

/* The runtime engine changes the image in memory while it loads it */
static void test_load_file_is_a_private_copy(void)
{
	size_t size = 0;

	tmp_write("file", "abc", 3);

	char *first = ocre_platform_load_file(tmp_path("file"), 0, &size);
	char *second = ocre_platform_load_file(tmp_path("file"), 0, &size);
	TEST_ASSERT_NOT_NULL(first);
	TEST_ASSERT_NOT_NULL(second);

	first[0] = 'x';
	TEST_ASSERT_EQUAL_CHAR('a', second[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(first, size));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(second, size));

	char *third = ocre_platform_load_file(tmp_path("file"), 0, &size);
	TEST_ASSERT_NOT_NULL(third);
	TEST_ASSERT_EQUAL_CHAR('a', third[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(third, size));
}

static void test_load_file_errors(void)
{
	size_t size = 0;
	int fds = count_open_fds();

	tmp_write("empty", "", 0);
	tmp_mkdir("directory");

	/* Who calls it prints errno */

	errno = 0;
	TEST_ASSERT_NULL(ocre_platform_load_file(NULL, 0, &size));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("missing"), 0, &size));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("empty"), 0, &size));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);

	/* Only a regular file can be an image */

	errno = 0;
	TEST_ASSERT_NULL(ocre_platform_load_file(tmp_path("directory"), 0, &size));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

#ifndef __ZEPHYR__
/* Opening it waits until somebody writes to it. This test has it open, so that a loader without the check ends too. */
static void test_load_fifo(void)
{
	size_t size = 0;
#ifdef __NuttX__
	const char *path = "/dev/unit-fifo"; /* It is a driver, so it cannot be in a file system */
#else
	const char *path = tmp_path("fifo");
#endif

	TEST_ASSERT_EQUAL_INT(0, mkfifo(path, 0600));

	int fd = open(path, O_RDWR | O_NONBLOCK);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(3, write(fd, "abc", 3));

	errno = 0;
	TEST_ASSERT_NULL(ocre_platform_load_file(path, 0, &size));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);

	/* And it was not read */

	char data[4];
	TEST_ASSERT_EQUAL_INT(3, read(fd, data, sizeof(data)));
	close(fd);
	TEST_ASSERT_EQUAL_INT(0, unlink(path));
}
#else
SKIPPED_TEST(test_load_fifo, "Zephyr has no mkfifo()")
#endif

static void test_load_file_without_memory(void)
{
	size_t size = 0;
	int fds = count_open_fds();

	tmp_write("file", "abc", 3);

	/* mmap() does not need this allocation, so there it works */

	fail_alloc_start(1);
	void *buffer = ocre_platform_load_file(tmp_path("file"), 0, &size);

	if (fail_alloc_stop()) {
		TEST_ASSERT_NULL(buffer);
	} else {
		TEST_ASSERT_NOT_NULL(buffer);
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(buffer, size));
	}

	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_unload_nothing(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_unload_file(NULL, 0));
}

static void test_lstat(void)
{
	struct stat st;

	tmp_write("file", "abc", 3);
	const bool has_links = tmp_symlink("file", "link");

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_lstat(tmp_path("file"), &st));
	TEST_ASSERT_TRUE(S_ISREG(st.st_mode));
	TEST_ASSERT_EQUAL_INT(3, st.st_size);

	/* Zephyr has no symbolic links */

	if (has_links) {
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_lstat(tmp_path("link"), &st));
		TEST_ASSERT_TRUE(S_ISLNK(st.st_mode));
	}

	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_lstat(tmp_path("missing"), &st));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

static void test_reserve_space(void)
{
	struct stat st;
	const int fd = open(tmp_path("file"), O_WRONLY | O_CREAT, 0644);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	/* The file is still empty. If the file system can do it, it has the space now. The function of NuttX only
	 * changes the size of the file, and Zephyr has none.
	 */

#ifdef OCRE_TEST_BOARD_DIRECTORY
	const bool can_reserve = false;
#else
	const bool can_reserve = !__real_fallocate(fd, 0, 0, 1) && !ftruncate(fd, 0);
#endif

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_reserve_space(fd, 1024 * 1024));
	TEST_ASSERT_EQUAL_INT(0, fsync(fd));
	TEST_ASSERT_EQUAL_INT(0, fstat(fd, &st));
	TEST_ASSERT_EQUAL_INT(0, st.st_size);

	if (can_reserve) {
		TEST_ASSERT_GREATER_OR_EQUAL_INT(1024 * 1024 / 512, st.st_blocks);
	}

	/* An empty part of an image */

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_reserve_space(fd, 0));

#ifndef __ZEPHYR__
	/* The errors of the system. Zephyr has no function that reserves space, so there is nothing that could fail. */

	static const struct {
		int error;
		int rc;
	} cases[] = {{ENOSPC, -1}, {EDQUOT, -1}, {EOPNOTSUPP, 0}, {ENOSYS, 0}, {EINTR, 0}};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		reserve_error = cases[i].error;
		TEST_ASSERT_EQUAL_INT(cases[i].rc, ocre_platform_reserve_space(fd, 1));
		TEST_ASSERT_EQUAL_INT(cases[i].error, errno);
	}
#endif

	close(fd);
}

static void test_free_space(void)
{
	uint64_t size = 0;

#ifdef __NuttX__
	/* The temporary files are in RAM, and nobody knows how many can still be there. The other one has no space. */

	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_get_free_space(tmp_dir, &size));
	size = 1;
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_get_free_space("/proc", &size));
	TEST_ASSERT_EQUAL_UINT64(0, size);
#else
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_get_free_space(tmp_dir, &size));
	TEST_ASSERT_GREATER_THAN_UINT64(4096, size);
#endif
#ifdef __ZEPHYR__
	/* It only looks which file system the path belongs to */

	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_get_free_space("/missing", &size));
#else
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_get_free_space(tmp_path("missing"), &size));
#endif
}

static void test_rename_new(void)
{
	char path[512];

	snprintf(path, sizeof(path), "%s", tmp_path("rename-a"));
	tmp_mkdir("rename-a");
	tmp_write("rename-a/file", "abc", 3);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_rename_new(path, tmp_path("rename-b")));
	TEST_ASSERT_TRUE(tmp_exists("rename-b/file"));
	TEST_ASSERT_FALSE(tmp_exists("rename-a"));

	/* rename() would replace the empty directory */

	tmp_mkdir("rename-a");
	tmp_mkdir("rename-c");
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_rename_new(path, tmp_path("rename-c")));
	TEST_ASSERT_EQUAL_INT(EEXIST, errno);
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_rename_new(path, tmp_path("no/directory")));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

static void test_random(void)
{
	unsigned char a[32] = {0}, b[32] = {0};

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(a, sizeof(a) - 1));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(b, sizeof(b) - 1));
	TEST_ASSERT_NOT_EQUAL(0, memcmp(a, b, sizeof(a)));

	/* Nothing beyond the end */

	TEST_ASSERT_EQUAL_UINT8(0, a[sizeof(a) - 1]);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_random(NULL, 0));
}

static void test_user_memory(void)
{
	char *p = ocre_platform_malloc(4);
	TEST_ASSERT_NOT_NULL(p);
	memcpy(p, "abc", 4);

	p = ocre_platform_realloc(p, 100000);
	TEST_ASSERT_NOT_NULL(p);
	TEST_ASSERT_EQUAL_STRING("abc", p);
	memset(p, 0, 100000);

	ocre_platform_free(p);
	ocre_platform_free(NULL);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_load_file);
	RUN_TEST(test_load_large_file);
	RUN_TEST(test_load_file_in_parts);
	RUN_TEST(test_load_part);
	RUN_TEST(test_load_part_outside);
	RUN_TEST(test_load_file_is_a_private_copy);
	RUN_TEST(test_load_file_errors);
	RUN_TEST(test_load_fifo);
	RUN_TEST(test_load_file_without_memory);
	RUN_TEST(test_unload_nothing);
	RUN_TEST(test_lstat);
	RUN_TEST(test_free_space);
	RUN_TEST(test_reserve_space);
	RUN_TEST(test_rename_new);
	RUN_TEST(test_random);
	RUN_TEST(test_user_memory);
	return UNITY_END();
}
