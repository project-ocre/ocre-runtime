/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download_file() for Zephyr, with a fake HTTP client that behaves as the one of Zephyr */

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/download.h>

#include "capture.h"
#include "fail_alloc.h"
#include "fake_http.h"
#include "files.h"

static int listener;
static int port;

void setUp(void)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);

	tmp_dir_create();

	/* It only accepts the connection */

	listener = socket(AF_INET, SOCK_STREAM, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
	TEST_ASSERT_EQUAL_INT(0, bind(listener, (struct sockaddr *)&address, len));
	TEST_ASSERT_EQUAL_INT(0, listen(listener, 5));
	TEST_ASSERT_EQUAL_INT(0, getsockname(listener, (struct sockaddr *)&address, &len));
	port = ntohs(address.sin_port);

	fake_answer = (struct fake_answer){.status = 200};
}

void tearDown(void)
{
	fail_alloc_stop();
	close(listener);
	tmp_dir_remove();
}

static int download_url(const char *url)
{
	const int fds = count_open_fds();

	capture_start();
	int result = ocre_platform_download_file(url, tmp_path("a"), STDERR_FILENO);
	capture_stop();

	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

	return result;
}

static int download(void)
{
	char url[64];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/dir/file.wasm", port);

	return download_url(url);
}

/* There is a message, and no file that looks like an image */
static void assert_failed(int result, const char *message)
{
	TEST_ASSERT_NOT_EQUAL_INT(0, result);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, message), captured_stderr);
	TEST_ASSERT_FALSE(tmp_exists("a"));
	TEST_ASSERT_FALSE(tmp_exists(".download"));
}

static void assert_content(const char *expected)
{
	char content[256] = "";

	FILE *f = fopen(tmp_path("a"), "rb");
	TEST_ASSERT_NOT_NULL(f);
	size_t len = fread(content, 1, sizeof(content) - 1, f);
	fclose(f);

	TEST_ASSERT_EQUAL_size_t(strlen(expected), len);
	TEST_ASSERT_EQUAL_STRING(expected, content);
}

static void test_one_part(void)
{
	fake_answer.parts = (const char *const[]){"abc", NULL};

	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_EQUAL_STRING("127.0.0.1 /dir/file.wasm", fake_request);
	assert_content("abc");
}

/* Only the data is in the file, and not what is around it */
static void test_several_parts(void)
{
	fake_answer.parts = (const char *const[]){"", "abc", "", "defg", "h", NULL};
	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abcdefgh");

	/* The last part can be empty */

	fake_answer.parts = (const char *const[]){"abc", "", NULL};
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));
	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abc");
}

/* The system crashed during the last download */
static void test_replaces_leftovers(void)
{
	tmp_write(".download", "a longer text", strlen("a longer text"));
	fake_answer.parts = (const char *const[]){"abc", NULL};

	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abc");
	TEST_ASSERT_FALSE(tmp_exists(".download"));
}

static void test_not_found(void)
{
	fake_answer.status = 404;

	/* The answer usually has a page that explains the error. It fits in one part, or it does not. */

	fake_answer.parts = (const char *const[]){"", NULL};
	assert_failed(download(), "404");
	fake_answer.parts = (const char *const[]){"Not found", NULL};
	assert_failed(download(), "404");
	fake_answer.parts = (const char *const[]){"Not", " found", NULL};
	assert_failed(download(), "404");
}

static void test_other_status(void)
{
	static const int statuses[] = {204, 301, 403, 500, 503};

	for (size_t i = 0; i < sizeof(statuses) / sizeof(statuses[0]); i++) {
		char expected[8];

		snprintf(expected, sizeof(expected), "%d", statuses[i]);
		fake_answer.status = statuses[i];
		fake_answer.parts = (const char *const[]){"text", NULL};
		assert_failed(download(), expected);
	}
}

static void test_connection_lost(void)
{
	/* Without any answer, in the middle, and before the first part */

	fake_answer.parts = NULL;
	assert_failed(download(), "0");

	fake_answer.result = -ECONNRESET;
	assert_failed(download(), "HTTP Client error");
	fake_answer.parts = (const char *const[]){"abc", "def", NULL};
	assert_failed(download(), "HTTP Client error");
}

static void test_no_space(void)
{
	const struct rlimit small = {.rlim_cur = 4, .rlim_max = RLIM_INFINITY};
	const struct rlimit unlimited = {.rlim_cur = RLIM_INFINITY, .rlim_max = RLIM_INFINITY};
	const char *const *const answers[] = {
		(const char *const[]){"abcdefgh", NULL},
		(const char *const[]){"abc", "defgh", NULL},
		(const char *const[]){"abcdefgh", "i", NULL},
	};

	/* Writing more than this to a file fails. The messages go to a file too, so only the result is checked. */

	signal(SIGXFSZ, SIG_IGN);

	for (size_t i = 0; i < sizeof(answers) / sizeof(answers[0]); i++) {
		char url[64];

		fake_answer.parts = answers[i];
		snprintf(url, sizeof(url), "http://127.0.0.1:%d/a", port);
		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &small));
		int result = ocre_platform_download_file(url, tmp_path("a"), -1);
		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &unlimited));

		TEST_ASSERT_NOT_EQUAL_INT(0, result);
		TEST_ASSERT_FALSE(tmp_exists("a"));
	}
}

static void test_no_server(void)
{
	close(listener);
	assert_failed(download(), "connect()");
	listener = -1;
}

static void test_invalid_urls(void)
{
	static const struct {
		const char *url;
		const char *message;
	} cases[] = {
		{"127.0.0.1/a", "Missing URL schema"},	       {"http://127.0.0.1", "Missing URL path"},
		{"ftp://127.0.0.1/a", "Unsupported"},	       {"http:///a", "Missing URL host"},
		{"http://127.0.0.1:123456/a", "Invalid port"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		assert_failed(download_url(cases[i].url), cases[i].message);
	}
}

static void test_no_directory(void)
{
	char url[64];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/a", port);
	capture_start();
	int result = ocre_platform_download_file(url, tmp_path("missing/a"), STDERR_FILENO);
	capture_stop();
	assert_failed(result, "Failed to create file");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_one_part);
	RUN_TEST(test_several_parts);
	RUN_TEST(test_replaces_leftovers);
	RUN_TEST(test_not_found);
	RUN_TEST(test_other_status);
	RUN_TEST(test_connection_lost);
	RUN_TEST(test_no_space);
	RUN_TEST(test_no_server);
	RUN_TEST(test_invalid_urls);
	RUN_TEST(test_no_directory);
	return UNITY_END();
}
