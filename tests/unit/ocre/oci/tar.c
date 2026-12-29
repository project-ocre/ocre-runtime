/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The content of the files in a tar file. The tests for the layers have everything about the headers. */

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "oci/tar.h"

#include "oci_fixture.h"

static struct bytes tar;
static struct bytes found; /* The name of each file, and its content */
static struct ocre_oci_tar *reader;
static const char *refused_entry;
static bool refuse_content;

static int entry(void *context, const struct ocre_oci_file *file, struct ocre_error *error)
{
	char text[128];

	TEST_ASSERT_EQUAL_PTR(&found, context);
	snprintf(text, sizeof(text), "[%s %d %d]", file->path, (int)file->offset, (int)file->size);
	bytes_add_text(&found, text);

	if (refused_entry && !strcmp(file->path, refused_entry)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "refused");
		return -1;
	}

	return 0;
}

static int content(void *context, const void *data, size_t size, struct ocre_error *error)
{
	/* Nobody has to handle an empty part */

	TEST_ASSERT_GREATER_THAN_size_t(0, size);
	bytes_add(context, data, size);

	if (refuse_content) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "disk is full");
		return -1;
	}

	return 0;
}

static void invalid(void *context, const char *problem, struct ocre_error *error)
{
	(void)context;
	ocre_error_set(error, OCRE_ERROR_FAILED, "invalid: %s", problem);
}

static int too_large(void *context, struct ocre_error *error)
{
	(void)context;
	ocre_error_set(error, OCRE_ERROR_FAILED, "too large");

	return -1;
}

void setUp(void)
{
	refused_entry = NULL;
	refuse_content = false;
}

void tearDown(void)
{
	ocre_oci_tar_destroy(reader);
	reader = NULL;
	bytes_free(&tar);
	bytes_free(&found);
}

static int read_all(size_t piece, uint64_t max_size)
{
	const struct ocre_oci_tar_options options = {
		.max_size = max_size,
		.entry = entry,
		.content = content,
		.invalid = invalid,
		.too_large = too_large,
		.context = &found,
	};
	struct ocre_error error = {0};
	int rc = 0;

	ocre_oci_tar_destroy(reader);
	bytes_free(&found);
	reader = ocre_oci_tar_create(&options);
	TEST_ASSERT_NOT_NULL(reader);

	for (size_t i = 0; !rc && i < tar.size; i += piece) {
		rc = ocre_oci_tar_write(reader, tar.data + i, piece < tar.size - i ? piece : tar.size - i, &error);
	}

	if (!rc) {
		rc = ocre_oci_tar_finish(reader, &error);
	}

	return check_error(rc, &error);
}

static void assert_found(const char *expected)
{
	bytes_add(&found, "", 1);
	TEST_ASSERT_EQUAL_STRING(expected, found.data);
}

/* 512 bytes have no padding, and an extension is not content */

static void make_tar(void)
{
	char block[513];

	memset(block, 'x', 512);
	block[512] = '\0';
	tar_add(&tar, '0', "a", "hello");
	tar_add(&tar, '0', "empty", "");
	tar_add(&tar, '5', "dir/", "");
	tar_add_record(&tar, 'x', "path", "long");
	tar_add(&tar, '0', "short", "world");
	tar_add(&tar, '0', "block", block);
	tar_add(&tar, '0', "last", "!");
	tar_end(&tar);
}

static void test_content(void)
{
	static const size_t pieces[] = {1, 3, 511, 512, 513, 1000, 100000};
	char expected[1024];
	char block[513];

	make_tar();
	memset(block, 'x', 512);
	block[512] = '\0';
	snprintf(expected, sizeof(expected),
		 "[a 512 5]hello[empty 1536 0][dir/ 2048 0][long 3584 5]world[block 4608 512]%s[last 5632 1]!", block);

	for (size_t i = 0; i < sizeof(pieces) / sizeof(pieces[0]); i++) {
		ASSERT_WORKS(read_all(pieces[i], UINT64_MAX));
		assert_found(expected);
	}
}

static void test_functions_fail(void)
{
	make_tar();
	refused_entry = "long";
	ASSERT_FAILS("refused", read_all(100, UINT64_MAX));
	assert_found("[a 512 5]hello[empty 1536 0][dir/ 2048 0][long 3584 5]");

	refused_entry = NULL;
	refuse_content = true;
	ASSERT_FAILS("disk is full", read_all(100000, UINT64_MAX));
	assert_found("[a 512 5]hello");
}

static void test_limits(void)
{
	make_tar();
	ASSERT_FAILS("too large", read_all(512, 5632));
	ASSERT_WORKS(read_all(512, 5633));

	tar.size = 700;
	ASSERT_FAILS("invalid: the tar file is not complete", read_all(512, UINT64_MAX));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_content);
	RUN_TEST(test_functions_fail);
	RUN_TEST(test_limits);
	return UNITY_END();
}
