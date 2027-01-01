/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The names of the images that are here */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "oci/digest.h"
#include "oci/names.h"

#include "files.h"

#define HEX_1 "1111111111111111111111111111111111111111111111111111111111111111"
#define HEX_2 "2222222222222222222222222222222222222222222222222222222222222222"

static uint8_t digest_1[OCRE_OCI_DIGEST_SIZE];
static uint8_t digest_2[OCRE_OCI_DIGEST_SIZE];
static int write_result;

ssize_t __real_write(int fd, const void *data, size_t len);
ssize_t __wrap_write(int fd, const void *data, size_t len);

/* 0 is a normal write, 1 is a disk without space for all of it */
ssize_t __wrap_write(int fd, const void *data, size_t len)
{
	return __real_write(fd, data, write_result ? len / 2 : len);
}

void setUp(void)
{
	tmp_dir_create();
	memset(digest_1, 0x11, sizeof(digest_1));
	memset(digest_2, 0x22, sizeof(digest_2));
	write_result = 0;
}

void tearDown(void)
{
	write_result = 0;
	tmp_dir_remove();
}

static void write_names(const char *text)
{
	tmp_write("names", text, strlen(text));
}

static void assert_names(const char *expected)
{
	char text[1024];

	text[tmp_read("names", text, sizeof(text) - 1)] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, text);
	TEST_ASSERT_FALSE(tmp_exists(".names"));
}

static void assert_digest(const char *name, const uint8_t *expected)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {0};

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_find(tmp_dir, name, digest));
	TEST_ASSERT_EQUAL_MEMORY(expected, digest, sizeof(digest));
}

static void test_no_file(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "hello:1.0", digest));
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_set(tmp_dir, "hello:1.0", NULL));
	TEST_ASSERT_FALSE(tmp_exists("names"));
}

static void test_add(void)
{
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "ghcr.io/user/hello:1.0", digest_1));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "hello:latest", digest_1));
	assert_names("ghcr.io/user/hello:1.0=sha256:" HEX_1 "\nhello:latest=sha256:" HEX_1 "\n");
	assert_digest("ghcr.io/user/hello:1.0", digest_1);
	assert_digest("hello:latest", digest_1);
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("names"), &st));
#ifndef __ZEPHYR__ /* It has no users, and no permissions */
	TEST_ASSERT_EQUAL_INT(0600, st.st_mode & 0777);
#endif
}

/* A new version of an image has the same name */

static void test_move(void)
{
	write_names("a:1=sha256:" HEX_1 "\nb:1=sha256:" HEX_1 "\n");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "a:1", digest_2));
	assert_names("b:1=sha256:" HEX_1 "\na:1=sha256:" HEX_2 "\n");
	assert_digest("a:1", digest_2);
	assert_digest("b:1", digest_1);
}

static void test_remove(void)
{
	write_names("a:1=sha256:" HEX_1 "\nb:1=sha256:" HEX_2 "\n");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "a:1", NULL));
	assert_names("b:1=sha256:" HEX_2 "\n");
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_set(tmp_dir, "a:1", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "b:1", NULL));
	assert_names("");
}

/* One name is the start of the other one */

static void test_similar(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	write_names("hello:1.0=sha256:" HEX_1 "\n");
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "hello:1", digest));
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "hello:1.0.1", digest));
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "", digest));
}

/* Somebody has changed the file. The lines that are right still work, also the last one without its end. */

static void test_damaged(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	write_names("\nno digest\n=sha256:" HEX_1 "\na:1=sha256:1234\nb:1=sha256:" HEX_1 "\nc:1=\nd:1=sha256:" HEX_2);
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "a:1", digest));
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_names_find(tmp_dir, "c:1", digest));
	assert_digest("b:1", digest_1);
	assert_digest("d:1", digest_2);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(tmp_dir, "e:1", digest_1));
	assert_names("b:1=sha256:" HEX_1 "\nd:1=sha256:" HEX_2 "\ne:1=sha256:" HEX_1 "\n");
}

/* These would change the lines of others */

static void test_invalid(void)
{
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "", digest_1));
	TEST_ASSERT_EQUAL_INT(EINVAL, errno);
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "a=b", digest_1));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "a\nb", digest_1));
	TEST_ASSERT_FALSE(tmp_exists("names"));
}

static void test_no_space(void)
{
	write_names("a:1=sha256:" HEX_1 "\n");
	write_result = 1;
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "b:1", digest_2));
	TEST_ASSERT_EQUAL_INT(ENOSPC, errno);
	assert_names("a:1=sha256:" HEX_1 "\n");
}

/* An error is not the same as "there are no names", or the next change would remove all of them */

static void test_unreadable(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	tmp_mkdir("names");
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_find(tmp_dir, "a:1", digest));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "a:1", digest_1));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_names_set(tmp_dir, "a:1", NULL));
}

static int stop_at_b(void *arg, const char *name, const uint8_t *digest)
{
	(void)digest;
	(*(int *)arg)++;

	return strcmp(name, "b:1") ? 0 : 7;
}

static void test_list_stops(void)
{
	int count = 0;

	write_names("a:1=sha256:" HEX_1 "\nb:1=sha256:" HEX_1 "\nc:1=sha256:" HEX_1 "\n");
	TEST_ASSERT_EQUAL_INT(7, ocre_oci_names_list(tmp_dir, stop_at_b, &count));
	TEST_ASSERT_EQUAL_INT(2, count);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_no_file);
	RUN_TEST(test_add);
	RUN_TEST(test_move);
	RUN_TEST(test_remove);
	RUN_TEST(test_similar);
	RUN_TEST(test_damaged);
	RUN_TEST(test_invalid);
	RUN_TEST(test_no_space);
	RUN_TEST(test_unreadable);
	RUN_TEST(test_list_stops);
	return UNITY_END();
}
