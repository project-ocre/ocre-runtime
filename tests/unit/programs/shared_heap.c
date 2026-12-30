/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The memory that the containers of a working directory have in common */

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "../../../src/programs/common/shared_heap.h"

#include "files.h"

#define SIZE 8192

/* The names of the memory, to remove it at the end */
static char names[6][96];
static int names_count;

static void read_id(const char *directory, char *id, size_t size)
{
	char path[600];

	snprintf(path, sizeof(path), "%s/shared-heap", directory);

	const int fd = open(path, O_RDONLY | O_CLOEXEC);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	const ssize_t len = read(fd, id, size - 1);

	close(fd);
	TEST_ASSERT_EQUAL_INT(32, len);
	id[len] = '\0';
}

static char *map_in(const char *directory)
{
	char id[64];
	struct stat st;
	char *memory = ocre_shared_heap_map(directory, SIZE);

	TEST_ASSERT_NOT_NULL(memory);
	read_id(directory, id, sizeof(id));
	TEST_ASSERT_EQUAL_INT(0, stat(directory, &st));
	snprintf(names[names_count++], sizeof(names[0]), "/ocre-shared-heap-%s-%jx-%jx", id, (uintmax_t)st.st_dev,
		 (uintmax_t)st.st_ino);

	return memory;
}

static char *map(void)
{
	return map_in(tmp_dir);
}

void setUp(void)
{
	names_count = 0;
	tmp_dir_create();
}

void tearDown(void)
{
	for (int i = 0; i < names_count; i++) {
		shm_unlink(names[i]);
	}

	tmp_dir_remove();
}

static void test_same_directory(void)
{
	struct stat st;
	char *first = map();
	char *second = map();

	/* Different processes use it in this way */

	strcpy(first + SIZE - 10, "hello");
	TEST_ASSERT_EQUAL_STRING("hello", second + SIZE - 10);
	TEST_ASSERT_EQUAL_STRING(names[0], names[1]);
	TEST_ASSERT_EQUAL_INT(0, munmap(first, SIZE));
	TEST_ASSERT_EQUAL_INT(0, munmap(second, SIZE));

	/* It stays when nobody uses it. Other users cannot read which one it is. */

	first = map();
	TEST_ASSERT_EQUAL_STRING("hello", first + SIZE - 10);
	TEST_ASSERT_EQUAL_INT(0, munmap(first, SIZE));
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("shared-heap"), &st));
	TEST_ASSERT_EQUAL_HEX(0600, st.st_mode & 0777);
}

/* The next directory often gets the number of the one that was removed */
static void test_new_directory(void)
{
	char *memory = map();

	strcpy(memory, "secret");
	TEST_ASSERT_EQUAL_INT(0, munmap(memory, SIZE));
	tmp_dir_remove();
	tmp_dir_create();
	memory = map();
	TEST_ASSERT_EQUAL_STRING("", memory);
	TEST_ASSERT_EQUAL_INT(0, munmap(memory, SIZE));
}

/* A backup has the same file, but its containers must not change the memory of the original */
static void test_copied_directory(void)
{
	char id[64];
	char copy[512];
	char links[512];
	char *memory = map();

	strcpy(memory, "original");
	read_id(tmp_dir, id, sizeof(id));
	tmp_mkdir("copy");
	tmp_write("copy/shared-heap", id, strlen(id));
	snprintf(copy, sizeof(copy), "%s", tmp_path("copy"));

	char *other = map_in(copy);

	TEST_ASSERT_EQUAL_STRING("", other);
	strcpy(other, "copy");
	TEST_ASSERT_EQUAL_STRING("original", memory);
	TEST_ASSERT_EQUAL_INT(0, munmap(other, SIZE));

	/* With "cp -al" and some backup programs, it is even the same file */

	tmp_mkdir("links");
	TEST_ASSERT_EQUAL_INT(0, link(tmp_path("shared-heap"), tmp_path("links/shared-heap")));
	snprintf(links, sizeof(links), "%s", tmp_path("links"));
	other = map_in(links);
	TEST_ASSERT_EQUAL_STRING("", other);
	TEST_ASSERT_EQUAL_INT(0, munmap(memory, SIZE));
	TEST_ASSERT_EQUAL_INT(0, munmap(other, SIZE));
}

/* The system went down while the file was written */
static void test_damaged_file(void)
{
	tmp_write("shared-heap", "0123", 4);
	TEST_ASSERT_EQUAL_INT(0, munmap(map(), SIZE));
	tmp_write("shared-heap", "../4567890123456789012345678901/x", 32);
	TEST_ASSERT_EQUAL_INT(0, munmap(map(), SIZE));
	TEST_ASSERT_TRUE(strcmp(names[0], names[1]));
}

static void test_failures(void)
{
	/* There is not enough memory. The container must not start, because it would end at its first write. */

	struct rlimit old, limit;

	signal(SIGXFSZ, SIG_IGN);
	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_FSIZE, &old));
	limit = old;
	limit.rlim_cur = SIZE / 2;
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &limit));

	char *memory = ocre_shared_heap_map(tmp_dir, SIZE);

	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &old));
	TEST_ASSERT_NULL(memory);
	TEST_ASSERT_EQUAL_INT(0, munmap(map(), SIZE));

	/* Somebody else has put a link there */

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("shared-heap")));
	TEST_ASSERT_EQUAL_INT(0, symlink("/dev/null", tmp_path("shared-heap")));
	TEST_ASSERT_NULL(ocre_shared_heap_map(tmp_dir, SIZE));
	TEST_ASSERT_NULL(ocre_shared_heap_map("/missing", SIZE));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_same_directory);
	RUN_TEST(test_new_directory);
	RUN_TEST(test_copied_directory);
	RUN_TEST(test_damaged_file);
	RUN_TEST(test_failures);

	return UNITY_END();
}
