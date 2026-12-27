/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Download of images. Check ocre/context.h. The downloads themselves are tested in platform/download.c. */

#include <unity.h>

#include <ocre/ocre.h>

#include "fail_alloc.h"
#include "files.h"
#include "http_server.h"
#include "ocre_fixture.h"

static char url[64];
static int port;

void setUp(void)
{
	ocre_fixture_set_up();
	port = http_server_start("abc", 3);
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/file", port);
}

void tearDown(void)
{
	http_server_stop();
	ocre_fixture_tear_down();
}

static void test_pull(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_context_pull_image(context, url, "a.wasm", -1, NULL));
	TEST_ASSERT_TRUE(tmp_exists("images/a.wasm"));
}

static void test_pull_does_not_overwrite(void)
{
	tmp_write("images/a.wasm", "original", 8);

	struct ocre_error error;

	TEST_ASSERT_EQUAL_INT(1, ocre_context_pull_image(context, url, "a.wasm", -1, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_EXISTS, error.code);
	TEST_ASSERT_EQUAL_STRING("Image 'a.wasm' already exists", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
}

static void test_pull_failure(void)
{
	struct ocre_error error;

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/missing", port);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, url, "a.wasm", -1, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, error.code);
	TEST_ASSERT_EQUAL_STRING("The server answered with the status 404", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_FALSE(tmp_exists("images/a.wasm"));
}

static void test_pull_invalid_arguments(void)
{
	const char *const names[] = {"../a.wasm", "", ".a", "A", NULL};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, url, names[i], -1, NULL));
	}

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(NULL, url, "a.wasm", -1, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, NULL, "a.wasm", -1, NULL));
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
	TEST_ASSERT_FALSE(tmp_exists("a.wasm"));
}

static void test_pull_without_memory(void)
{
	fail_alloc_start(1);
	int result = ocre_context_pull_image(context, url, "a.wasm", -1, NULL);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_LESS_THAN_INT(0, result);
	TEST_ASSERT_FALSE(tmp_exists("images/a.wasm"));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_pull);
	RUN_TEST(test_pull_does_not_overwrite);
	RUN_TEST(test_pull_failure);
	RUN_TEST(test_pull_invalid_arguments);
	RUN_TEST(test_pull_without_memory);
	return UNITY_END();
}
