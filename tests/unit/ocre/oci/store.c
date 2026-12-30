/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The images are listed, found and removed. These ones only have their settings. */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "oci/names.h"
#include "oci/store.h"
#include "util/rm_rf.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

/* The first 14 digits of A and B are the same */
#define ZEROS "00000000000000000000000000000000000000000000000000"
#define HEX_A "aaaaaaaaaaaaaa" ZEROS
#define HEX_B                                                                                                          \
	"aaaaaaaaaaaaaab"                                                                                              \
	"0000000000000000000000000000000000000000000000000"
#define HEX_C "cccccccccccccc" ZEROS

static char dir[] = "/tmp/ocre-store-XXXXXX";
static char listed[512];
static int fail_list; /* The callback stops at this image. 0 is never */

static void make_file(const char *directory, const char *name, const char *content, size_t size)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/%s", dir, directory);

	if (mkdir(path, 0755)) {
		TEST_ASSERT_EQUAL_INT(EEXIST, errno);
	}

	snprintf(path, sizeof(path), "%s/%s/%s", dir, directory, name);

	FILE *file = fopen(path, "w");

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	fwrite(content, 1, size, file);
	fclose(file);
}

static bool is_there(const char *path)
{
	char text[256];

	snprintf(text, sizeof(text), "%s/%s", dir, path);

	return !access(text, F_OK);
}

static void get_digest(const char *hex, uint8_t *digest)
{
	char text[OCRE_OCI_DIGEST_TEXT_SIZE + 1];

	snprintf(text, sizeof(text), "sha256:%s", hex);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_digest_parse(text, digest));
}

/* Each image has a layer of its own, and all have the layer of C */

static void make_image(const char *hex)
{
	char info[512];
	char directory[OCRE_OCI_IMAGE_DIR_SIZE];
	const int len = snprintf(info, sizeof(info), "platform=wasip1/wasm%cprogram_layer=%s%clayer=%s%clayer=%s%c", 0,
				 hex, 0, hex, 0, HEX_C, 0);

	snprintf(directory, sizeof(directory), "sha256-%s", hex);
	make_file(directory, "info", info, (size_t)len);
	make_file(directory, "manifest", "{}", 2);
	make_file("layers", hex, "x", 1);
	make_file("layers", HEX_C, "x", 1);
}

static void set_name(const char *name, const char *hex)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	get_digest(hex, digest);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(dir, name, digest));
}

void setUp(void)
{
	strcpy(dir + strlen(dir) - 6, "XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(dir));
	listed[0] = '\0';
	fail_list = 0;
}

void tearDown(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
}

/* 0 is never. Otherwise, the n-th call fails. */
static int fail_readdir;

struct dirent *__real_readdir(DIR *directory);
struct dirent *__wrap_readdir(DIR *directory);

struct dirent *__wrap_readdir(DIR *directory)
{
	if (fail_readdir && !--fail_readdir) {
		errno = EIO;
		return NULL;
	}

	return __real_readdir(directory);
}

static int add_listed(void *arg, const struct ocre_oci_image *image)
{
	char text[128];

	TEST_ASSERT_EQUAL_PTR(dir, arg);

	if (image->info) {
		TEST_ASSERT_EQUAL_STRING("wasip1/wasm", image->info->platform);
	} else {
		TEST_ASSERT_EQUAL_INT(EINVAL, image->error);
		strcat(listed, "damaged:");
	}

	snprintf(text, sizeof(text), "%s=%02x%02x ", image->name ? image->name : "none", image->digest[0],
		 image->digest[7]);
	strcat(listed, text);

	return fail_list && !--fail_list ? 5 : 0;
}

static void test_list(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_list(dir, add_listed, dir));
	TEST_ASSERT_EQUAL_STRING("", listed);

	make_image(HEX_A);
	make_image(HEX_B);
	make_image(HEX_C);
	set_name("b:1", HEX_B);
	set_name("a:1", HEX_A);
	set_name("b:2", HEX_B);

	/* The image of this name was never complete, and these are no images */

	set_name("gone:1", "1111111111111111111111111111111111111111111111111111111111111111");
	make_file("sha256-1234", "info", "x", 1);
	make_file(".load-1234567", "info", "x", 1);

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_list(dir, add_listed, dir));
	TEST_ASSERT_EQUAL_STRING("b:1=aab0 a:1=aa00 b:2=aab0 none=cc00 ", listed);

	for (int i = 1; i <= 4; i++) {
		fail_list = i;
		TEST_ASSERT_EQUAL_INT(5, ocre_oci_store_list(dir, add_listed, dir));
	}
}

static int remove_image(const char *hex, const char *name);

/* One damaged image does not hide the others */

static void test_list_damaged(void)
{
	make_image(HEX_A);
	make_image(HEX_B);
	make_image(HEX_C);
	set_name("a:1", HEX_A);
	set_name("b:1", HEX_B);
	make_file("sha256-" HEX_A, "info", "x", 1);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_list(dir, add_listed, dir));
	TEST_ASSERT_EQUAL_STRING("damaged:a:1=aa00 b:1=aab0 none=cc00 ", listed);

	/* The others can be removed, but the damaged one could need any layer. After it, everything goes away. */

	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_B, NULL));
	TEST_ASSERT_FALSE(is_there("sha256-" HEX_B));
	TEST_ASSERT_TRUE(is_there("layers/" HEX_A));
	TEST_ASSERT_TRUE(is_there("layers/" HEX_B));
	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_A, NULL));
	TEST_ASSERT_FALSE(is_there("layers/" HEX_A));
	TEST_ASSERT_FALSE(is_there("layers/" HEX_B));
	TEST_ASSERT_TRUE(is_there("layers/" HEX_C));
}

/* If a directory can only be read in part, the other images must not lose their layers */

static void test_directory_error(void)
{
	bool failed = true;

	for (int n = 1; failed; n++) {
		make_image(HEX_A);
		make_image(HEX_B);
		fail_readdir = n;

		const int rc = ocre_oci_store_clean(dir, false);

		failed = !fail_readdir;
		fail_readdir = 0;
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_TRUE(is_there("layers/" HEX_A));
		TEST_ASSERT_TRUE(is_there("layers/" HEX_B));
		TEST_ASSERT_TRUE(is_there("layers/" HEX_C));
	}
}

/* What was found, or the message */

static const char *find(const char *text)
{
	static char result[1200];
	uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {0};
	struct ocre_error error = {0};
	char *name;
	const int rc = check_error(ocre_oci_store_find(dir, text, digest, &name, &error), &error);

	if (rc) {
		TEST_ASSERT_NULL(name);
		snprintf(result, sizeof(result), "%s", error_text);
	} else {
		snprintf(result, sizeof(result), "%s=%02x%02x", name ? name : "none", digest[0], digest[7]);
	}

	free(name);

	return result;
}

#define ASSERT_FIND(expected, text) TEST_ASSERT_EQUAL_STRING(expected, find(text))

static void test_find_name(void)
{
	make_image(HEX_A);
	make_image(HEX_B);
	set_name("ghcr.io/user/hello:1.0", HEX_A);
	set_name("hello:latest", HEX_B);
	set_name("gone:latest", HEX_C);

	ASSERT_FIND("ghcr.io/user/hello:1.0=aa00", "ghcr.io/user/hello:1.0");
	ASSERT_FIND("hello:latest=aab0", "hello");
	ASSERT_FIND("hello:latest=aab0", "hello:latest");
	ASSERT_FIND("Image 'hello:1.0' does not exist", "hello:1.0");
	ASSERT_FIND("Image 'ghcr.io/user/hello:latest' does not exist", "ghcr.io/user/hello");

	/* The name is there, but the image is not */

	ASSERT_FIND("Image 'gone:latest' does not exist", "gone");
	TEST_ASSERT_NOT_NULL(strstr(find("Not/Valid"), "Not/Valid"));
}

/* Docker and Podman write another name into the file */

static void test_find_other_names(void)
{
	make_image(HEX_A);
	make_image(HEX_B);
	set_name("docker.io/library/one:latest", HEX_A);
	set_name("localhost/two:latest", HEX_B);
	set_name("docker.io/library/both:latest", HEX_A);
	set_name("localhost/both:latest", HEX_B);
	set_name("docker.io/library/three:latest", HEX_A);
	set_name("three:latest", HEX_B);

	ASSERT_FIND("docker.io/library/one:latest=aa00", "one");
	ASSERT_FIND("localhost/two:latest=aab0", "two");
	ASSERT_FIND("'both:latest' can be 'docker.io/library/both:latest' or 'localhost/both:latest'. "
		    "Write the complete name",
		    "both");
	ASSERT_FIND("localhost/both:latest=aab0", "localhost/both");
	ASSERT_FIND("three:latest=aab0", "three");
	ASSERT_FIND("Image 'localhost/one:latest' does not exist", "localhost/one");
	ASSERT_FIND("Image 'quay.io/one:latest' does not exist", "quay.io/one");
}

static void test_find_digest(void)
{
	make_image(HEX_A);
	make_image(HEX_B);
	make_file("sha256-" HEX_C, "manifest", "{}", 2);
	set_name("hello:latest", HEX_A);

	ASSERT_FIND("none=aa00", "sha256:" HEX_A);
	ASSERT_FIND("none=aab0", "sha256:aaaaaaaaaaaaaab");
	ASSERT_FIND("There are 2 images whose digest begins with 'sha256:aaaaaaaaaaaa'", "sha256:aaaaaaaaaaaa");
	ASSERT_FIND("Image 'sha256:bbbbbbbbbbbb' does not exist", "sha256:bbbbbbbbbbbb");

	/* It has no settings, so it is not an image */

	ASSERT_FIND("Image 'sha256:" HEX_C "' does not exist", "sha256:" HEX_C);

	/* The name before a digest is only for the user */

	ASSERT_FIND("none=aa00", "ghcr.io/user/hello:1.0@sha256:" HEX_A);
	ASSERT_FIND("Image 'sha256:" HEX_C "' does not exist", "hello@sha256:" HEX_C);

	static const char *const invalid[] = {"sha256:", "sha256:aaaaaaaaaaa", "sha256:AAAAAAAAAAAA",
					      "sha256:" HEX_A "0", "sha256:../../../../x"};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(find(invalid[i]), "is not a digest"), invalid[i]);
	}
}

static void test_find_not_readable(void)
{
	char path[64];

	snprintf(path, sizeof(path), "%s/names", dir);
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
	TEST_ASSERT_NOT_NULL(strstr(find("hello"), "The images cannot be read: "));
}

static int remove_image(const char *hex, const char *name)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	get_digest(hex, digest);

	return ocre_oci_store_remove(dir, digest, name);
}

/* The last name removes the image. A layer that another image has stays. */

static void test_remove_name(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	make_image(HEX_A);
	make_image(HEX_B);
	set_name("a:1", HEX_A);
	set_name("a:2", HEX_A);
	set_name("b:1", HEX_B);
	get_digest(HEX_A, digest);
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_store_has_name(dir, digest, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_oci_store_has_name(dir, digest, "a:1"));

	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_A, "a:1"));
	ASSERT_FIND("Image 'a:1' does not exist", "a:1");
	ASSERT_FIND("a:2=aa00", "a:2");
	TEST_ASSERT_TRUE(is_there("layers/" HEX_A));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_has_name(dir, digest, "a:2"));

	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_A, "a:2"));
	ASSERT_FIND("Image 'sha256:" HEX_A "' does not exist", "sha256:" HEX_A);
	TEST_ASSERT_FALSE(is_there("sha256-" HEX_A));
	TEST_ASSERT_FALSE(is_there("layers/" HEX_A));
	TEST_ASSERT_TRUE(is_there("layers/" HEX_C));
	TEST_ASSERT_TRUE(is_there("layers/" HEX_B));
	ASSERT_FIND("b:1=aab0", "b:1");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_has_name(dir, digest, NULL));
}

static void test_remove_digest(void)
{
	make_image(HEX_A);
	make_image(HEX_B);
	set_name("a:1", HEX_A);
	set_name("b:1", HEX_B);
	set_name("a:2", HEX_A);
	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_A, NULL));
	TEST_ASSERT_FALSE(is_there("sha256-" HEX_A));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_list(dir, add_listed, dir));
	TEST_ASSERT_EQUAL_STRING("b:1=aab0 ", listed);

	/* Without a name */

	make_image(HEX_A);
	TEST_ASSERT_EQUAL_INT(0, remove_image(HEX_A, NULL));
	TEST_ASSERT_FALSE(is_there("layers/" HEX_A));
}

static void test_no_memory(void)
{
	static const char *const texts[] = {"three", "sha256:" HEX_A, "x@sha256:" HEX_A, "hello"};

	make_image(HEX_A);
	make_image(HEX_B);
	set_name("localhost/three:latest", HEX_A);
	set_name("hello:latest", HEX_A);

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		bool failed = true;

		for (int n = 1; failed; n++) {
			uint8_t digest[OCRE_OCI_DIGEST_SIZE];
			struct ocre_error error = {0};
			char *name;

			fail_alloc_start(n);

			const int rc = ocre_oci_store_find(dir, texts[i], digest, &name, &error);

			failed = fail_alloc_stop();
			TEST_ASSERT_EQUAL_INT_MESSAGE(failed ? -1 : 0, check_error(rc, &error), texts[i]);
			free(name);
		}
	}

	/* Without memory for one step, the image is still complete, or completely gone after the next try */

	bool failed = true;

	for (int n = 1; failed; n++) {
		uint8_t digest[OCRE_OCI_DIGEST_SIZE];

		make_image(HEX_A);
		set_name("a:1", HEX_A);
		get_digest(HEX_A, digest);
		fail_alloc_start(n);

		const int rc = ocre_oci_store_remove(dir, digest, NULL);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_remove(dir, digest, NULL));
		TEST_ASSERT_FALSE(is_there("sha256-" HEX_A));
		TEST_ASSERT_FALSE(is_there("layers/" HEX_A));
		TEST_ASSERT_TRUE(is_there("layers/" HEX_B));
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_list);
	RUN_TEST(test_list_damaged);
	RUN_TEST(test_directory_error);
	RUN_TEST(test_find_name);
	RUN_TEST(test_find_other_names);
	RUN_TEST(test_find_digest);
	RUN_TEST(test_find_not_readable);
	RUN_TEST(test_remove_name);
	RUN_TEST(test_remove_digest);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
