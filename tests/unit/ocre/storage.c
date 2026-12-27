/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Lists of the images and the volumes. Check ocre/context.h. */

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <ocre/ocre.h>

#include "fail_alloc.h"
#include "files.h"
#include "ocre_fixture.h"

#define SHA256_OF_ABC "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

static char listed[1024];
static int listed_count;

void setUp(void)
{
	ocre_fixture_set_up();
	listed[0] = '\0';
	listed_count = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_fixture_tear_down();
}

static void add_image(void *arg, const struct ocre_image *image)
{
	const size_t len = strlen(listed);

	TEST_ASSERT_EQUAL_PTR(listed, arg);
	snprintf(listed + len, sizeof(listed) - len, "%s %d %s\n", image->name, (int)image->size, image->sha256);
	listed_count++;
}

static int list_images(const char *name)
{
	listed[0] = '\0';
	listed_count = 0;

	return ocre_context_get_images(context, name, add_image, listed, NULL);
}

static void add_volume(void *arg, const char *name)
{
	TEST_ASSERT_EQUAL_PTR(listed, arg);
	strcat(listed, name);
	strcat(listed, "\n");
	listed_count++;
}

static void test_images(void)
{
	/* Only complete images: a download has a name that begins with a dot */

	tmp_write("images/abc.wasm", "abc", 3);
	tmp_write("images/empty", "", 0);
	tmp_write("images/.download", "abc", 3);
	tmp_mkdir("images/directory");

	TEST_ASSERT_EQUAL_INT(0, list_images(NULL));
	TEST_ASSERT_NOT_NULL(strstr(listed, "abc.wasm 3 " SHA256_OF_ABC "\n"));
	TEST_ASSERT_NOT_NULL(strstr(listed, "empty 0 \n"));
	TEST_ASSERT_EQUAL_INT(2, listed_count);

	TEST_ASSERT_EQUAL_INT(0, list_images("abc.wasm"));
	TEST_ASSERT_EQUAL_STRING("abc.wasm 3 " SHA256_OF_ABC "\n", listed);
}

static void test_images_errors(void)
{
	tmp_write("file", "abc", 3);
	tmp_write("images/.download", "abc", 3);
	tmp_mkdir("images/directory");

	const char *const names[] = {"missing", "directory", ".download", "../file", "", "A"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, list_images(names[i]), names[i]);
	}

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_images(NULL, NULL, add_image, listed, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_images(context, NULL, NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, listed_count);
}

/* Files of 'a' with sizes close to the limits of the blocks and of the buffer. From sha256sum. */
static void test_images_digests(void)
{
	static const struct {
		size_t size;
		const char *digest;
	} files[] = {
		{55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
		{56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
		{63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
		{64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
		{65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
		{1023, "bc21b2851f3c650542fbce4c20c876064383e1c8ea1a5a385cea362df74e7f40"},
		{1024, "2edc986847e209b4016e141a6dc8716d3207350f416969382d431539bf292e4a"},
		{1025, "4a82297889eb505cf6b5cbdf69977afab4632d6557539782f657bd7dc78091a5"},
	};
	char data[1025];

	memset(data, 'a', sizeof(data));

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		tmp_write("images/file", data, files[i].size);
		TEST_ASSERT_EQUAL_INT(0, list_images("file"));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(listed, files[i].digest), files[i].digest);
	}
}

static void test_volumes(void)
{
	/* There is no directory until there is a volume */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_volumes(context, add_volume, listed, NULL));
	TEST_ASSERT_EQUAL_INT(0, listed_count);

	tmp_mkdir("volumes");
	tmp_mkdir("volumes/data");
	tmp_mkdir("volumes/other");
	tmp_mkdir("volumes/.hidden");
	tmp_write("volumes/file", "abc", 3);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_volumes(context, add_volume, listed, NULL));
	TEST_ASSERT_NOT_NULL(strstr(listed, "data\n"));
	TEST_ASSERT_NOT_NULL(strstr(listed, "other\n"));
	TEST_ASSERT_EQUAL_INT(2, listed_count);

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_volumes(NULL, add_volume, listed, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_volumes(context, NULL, NULL, NULL));
}

static void test_without_memory(void)
{
	tmp_write("images/a", "abc", 3);
	tmp_mkdir("volumes");
	tmp_mkdir("volumes/a");

	/* The path of the directory, and the path of what is in it */

	for (int i = 1; i <= 2; i++) {
		fail_alloc_start(i);
		int result = list_images(NULL);
		TEST_ASSERT_TRUE(fail_alloc_stop());
		TEST_ASSERT_LESS_THAN_INT(0, result);

		fail_alloc_start(i);
		result = ocre_context_get_volumes(context, add_volume, listed, NULL);
		TEST_ASSERT_TRUE(fail_alloc_stop());
		TEST_ASSERT_LESS_THAN_INT(0, result);
	}

	TEST_ASSERT_EQUAL_INT(0, listed_count);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_images);
	RUN_TEST(test_images_errors);
	RUN_TEST(test_images_digests);
	RUN_TEST(test_volumes);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
