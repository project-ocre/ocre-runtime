/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Download of images. Check ocre/context.h. The downloads themselves are tested in platform/download.c. */

#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/download.h>

#include "fail_alloc.h"
#include "files.h"
#include "http_server.h"
#include "oci/store.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"

#define NAME "ghcr.io/user/hello:1.0"

static char url[64];
static int port;
static struct bytes tar;
static struct ocre_error error;
static char loaded[256];

static void serve(size_t size)
{
	port = http_server_start((const char *)tar.data, size);
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/file", port);
}

void setUp(void)
{
	ocre_fixture_set_up();
	loaded[0] = '\0';
	tar = read_archive("ocre-image.tar.gz");
	serve(tar.size);
}

void tearDown(void)
{
	fail_alloc_stop();
	http_server_stop();
	bytes_free(&tar);
	ocre_error_clear(&error);
	ocre_fixture_tear_down();
}

static void add_name(void *arg, const char *name, const char *digest)
{
	TEST_ASSERT_EQUAL_INT(0, strncmp(digest, "sha256:", 7));
	TEST_ASSERT_EQUAL_PTR(loaded, arg);
	strcat(loaded, name);
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
	(void)arg;
	(void)image;
}

static bool has_image(const char *name)
{
	return !ocre_context_get_images(context, name, ignore_image, NULL, NULL);
}

/* The hidden directory of a download is there only as long as it runs */
static void assert_nothing_left(void)
{
	const struct dirent *entry;
	DIR *directory = opendir(tmp_path("images"));

	TEST_ASSERT_NOT_NULL(directory);

	while ((entry = readdir(directory))) {
		TEST_ASSERT_NULL_MESSAGE(strstr(entry->d_name, "load"), entry->d_name);
	}

	closedir(directory);
}

struct ocre_platform_downloads *__real_ocre_platform_downloads_open(struct ocre_error *problem);

/* Before this, a signal ends the process at once, so there must be nothing to clean up */
struct ocre_platform_downloads *__wrap_ocre_platform_downloads_open(struct ocre_error *problem)
{
	fail_alloc_pause(true);
	assert_nothing_left();
	fail_alloc_pause(false);

	return __real_ocre_platform_downloads_open(problem);
}

static void test_download(void)
{
	const struct ocre_image_options options = {.loaded = add_name, .arg = loaded};

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_download_image(context, url, NULL, -1, &options, &error),
				      error.text);
	TEST_ASSERT_EQUAL_STRING(NAME, loaded);
	TEST_ASSERT_TRUE(has_image(NAME));

	/* It replaces the one that is here */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_download_image(context, url, "a", -1, NULL, &error), error.text);
	TEST_ASSERT_TRUE(has_image("a:latest"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_download_image(context, url, "a", -1, NULL, NULL));
	assert_nothing_left();
}

static void test_download_failure(void)
{
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/missing", port);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(context, url, "a", -1, NULL, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, error.code);
	TEST_ASSERT_EQUAL_STRING("The server answered with the status 404", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_FALSE(has_image("a"));
	assert_nothing_left();
}

/* The download is complete, but the file is not. The other one is something else, and the reason comes from the reader.
 */
static void test_download_wrong_file(void)
{
	http_server_stop();
	serve(tar.size / 2);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(context, url, "a", -1, NULL, &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "not complete"), error.text);
	ocre_error_clear(&error);

	/* It could still be sending the data */

	http_server_stop();
	memset(tar.data, 'x', tar.size);
	serve(tar.size / 2);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(context, url, "a", -1, NULL, &error));
	TEST_ASSERT_NULL_MESSAGE(strstr(error.text, "could not be stored"), error.text);
	TEST_ASSERT_FALSE(has_image("a"));
	assert_nothing_left();
}

static void test_download_invalid_arguments(void)
{
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(context, url, "A/b", -1, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(NULL, url, "a", -1, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_download_image(context, NULL, "a", -1, NULL, &error));
	TEST_ASSERT_EQUAL_STRING("There is no context or no URL", error.text);
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
}

static void test_download_without_memory(void)
{
	bool failed = true;

	for (int n = 1; failed; n++) {
		fail_alloc_start(n);

		const int rc = ocre_context_download_image(context, url, "a", -1, NULL, NULL);

		failed = fail_alloc_stop();

		/* Without memory to select the parts that are needed, all of them are stored */

		TEST_ASSERT_TRUE(failed || !rc);
		TEST_ASSERT_EQUAL_INT(!rc, has_image("a"));

		if (failed && !rc) {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "a", NULL));
		}

		/* If only the end has no memory, the image is there, but its hidden directory stays until the next
		 * start */

		if (!rc) {
			TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(tmp_path("images"), true));
		}

		assert_nothing_left();
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_download);
	RUN_TEST(test_download_failure);
	RUN_TEST(test_download_wrong_file);
	RUN_TEST(test_download_invalid_arguments);
	RUN_TEST(test_download_without_memory);
	return UNITY_END();
}
