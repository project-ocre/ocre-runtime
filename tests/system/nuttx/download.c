/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download() for NuttX. The server is in the same device. */

#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "http_server.h"

#define DIRECTORY "/tmp/download"
#define FILE_PATH DIRECTORY "/a"

/* For all the other protocols. The end-to-end tests have a firmware with https. */
#define NO_HTTPS  "Only http is supported. This firmware has no https"

/* Larger than the buffers of the sockets and of the download */
static char data[20 * 1024 + 7];

static int port;
static struct ocre_error error;

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, mkdir(DIRECTORY, 0755));
}

/* rmdir() only works if there is nothing in it, including hidden files */
void tearDown(void)
{
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, rmdir(DIRECTORY));
}

/* Who gets the data: a file, which is removed after a failure */
struct sink {
	const char *path;
	size_t left; /* How much can be written before it fails */
	struct ocre_error *error;
};

static int write_file(void *arg, const void *piece, size_t size)
{
	struct sink *sink = arg;

	if (size > sink->left) {
		ocre_error_set(sink->error, OCRE_ERROR_FAILED, "No space left on device");
		return -1;
	}

	sink->left -= size;

	const int fd = open(sink->path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	const bool written = fd >= 0 && write(fd, piece, size) == (ssize_t)size;

	close(fd);

	return written ? 0 : -1;
}

static int download_file(const char *url, const char *path, size_t max, int messages, struct ocre_error *error)
{
	struct sink sink = {.path = path, .left = max, .error = error};

	unlink(path);

	const struct ocre_platform_request request = {
		.url = url,
		.write = write_file,
		.arg = &sink,
		.messages = messages,
	};
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(error);
	const int ret = downloads ? ocre_platform_download(downloads, &request, error) : -1;

	if (downloads && ret) {
		unlink(path);
	}

	ocre_platform_downloads_close(downloads);

	return ret;
}

static size_t max_size = SIZE_MAX;

static int download_url(const char *url)
{
	ocre_error_clear(&error);

	/* There is no progress to show, so it does not need a file for it */

	return download_file(url, FILE_PATH, max_size, -1, &error);
}

static int download(const char *path)
{
	char url[64];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);

	return download_url(url);
}

static void assert_downloaded(void)
{
	static char content[sizeof(data) + 1];

	int fd = open(FILE_PATH, O_RDONLY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	size_t size = 0;
	ssize_t len;
	while ((len = read(fd, content + size, sizeof(content) - size)) > 0) {
		size += len;
	}

	TEST_ASSERT_EQUAL_INT(0, close(fd));
	TEST_ASSERT_EQUAL_INT(0, unlink(FILE_PATH));
	TEST_ASSERT_EQUAL_size_t(sizeof(data), size);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data, content, sizeof(data)));
}

void test_download(void)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download("/file"), error.text);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
	assert_downloaded();
}

void test_download_redirect(void)
{
	static const char *const paths[] = {"/redirect-absolute", "/redirect"};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(paths[i]), error.text);
		assert_downloaded();
	}
}

static void assert_failed(int rc, const char *url, const char *text)
{
	TEST_ASSERT_NOT_EQUAL_MESSAGE(0, rc, url);
	TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_ERROR_FAILED, error.code, url);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(text, error.text, url);
}

void test_download_errors(void)
{
	static const char *const paths[][2] = {
		{"/missing", "The server answered with the status 404"},
		{"/incomplete", "The answer of the server is not complete, or not valid"},
		{"/redirect-local", NO_HTTPS},
	};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		assert_failed(download(paths[i][0]), paths[i][0], paths[i][1]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, access(FILE_PATH, F_OK), paths[i][0]);
	}
}

void test_download_invalid_urls(void)
{
	static const char invalid[] = "The URL is not valid. A valid one is, for example, http://example.com/image.tar";
	static const char *const urls[][2] = {
		{"", invalid},
		{"file:///etc/passwd", NO_HTTPS},
		{"https://127.0.0.1/a", NO_HTTPS},
		{"http://", "Failed to find the address of ''"},
	};

	for (size_t i = 0; i < sizeof(urls) / sizeof(urls[0]); i++) {
		assert_failed(download_url(urls[i][0]), urls[i][0], urls[i][1]);
	}
}

/* Whoever gets the data tells the reason, and it is the only one */
void test_download_no_space(void)
{
	max_size = 5000;
	assert_failed(download("/file"), "/file", "No space left on device");
	max_size = SIZE_MAX;
	TEST_ASSERT_EQUAL_INT(-1, access(FILE_PATH, F_OK));
}

/* What a program gets that wants to know more than the file */
struct answer {
	int status;
	size_t size;
	char headers[1024];
};

static int count_data(void *arg, const void *piece, size_t size)
{
	struct answer *answer = arg;

	(void)piece;
	answer->size += size;

	return 0;
}

static void add_header(void *arg, const char *name, const char *value)
{
	struct answer *answer = arg;
	const size_t len = strlen(answer->headers);

	snprintf(answer->headers + len, sizeof(answer->headers) - len, "%s=%s;", name, value);
}

/* With keep_redirection, and with one more header */
static struct answer ask(const char *path, const char *header)
{
	char url[128];
	struct answer answer = {.status = -1};
	const char *const headers[] = {"X-Test: 1", header, NULL};
	const struct ocre_platform_request request = {
		.url = url,
		.headers = headers,
		.keep_redirection = true,
		.status = &answer.status,
		.write = count_data,
		.header = add_header,
		.arg = &answer,
		.messages = -1,
	};
	struct ocre_error error = {0};
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(&error);

	TEST_ASSERT_NOT_NULL(downloads);
	snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);

	/* The second one must not have anything of the first one */

	for (int i = 0; i < 2; i++) {
		answer = (struct answer){.status = -1};
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_platform_download(downloads, &request, &error), error.text);
	}

	ocre_platform_downloads_close(downloads);

	return answer;
}

static void assert_has(const char *text, const char *part)
{
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, part), text);
}

/* The status and the headers are the answer, and the text that comes with an error is not the file */
static void test_status(void)
{
	struct answer answer = ask("/private", NULL);

	TEST_ASSERT_EQUAL_INT(401, answer.status);
	TEST_ASSERT_EQUAL_size_t(0, answer.size);
	assert_has(answer.headers, "WWW-Authenticate=Bearer realm=\"x\";");

	answer = ask("/private", "Authorization: Bearer abc");
	TEST_ASSERT_EQUAL_INT(200, answer.status);
	TEST_ASSERT_EQUAL_size_t(sizeof(data), answer.size);

	answer = ask("/missing", NULL);
	TEST_ASSERT_EQUAL_INT(404, answer.status);
	TEST_ASSERT_EQUAL_size_t(0, answer.size);
}

static void test_part(void)
{
	struct answer answer = ask("/file", "Range: bytes=1000-");

	TEST_ASSERT_EQUAL_INT(206, answer.status);
	TEST_ASSERT_EQUAL_size_t(sizeof(data) - 1000, answer.size);
	assert_has(answer.headers, "Content-Range=bytes 1000-");
}

static void test_kept_redirection(void)
{
	char location[128];

	snprintf(location, sizeof(location), "Location=http://127.0.0.1:%d/private;", port);

	const struct answer relative = ask("/redirect-private", NULL);

	TEST_ASSERT_EQUAL_INT(307, relative.status);
	TEST_ASSERT_EQUAL_size_t(0, relative.size);
	assert_has(relative.headers, location);

	/* The one of the server is not there too */

	TEST_ASSERT_NULL(strstr(strstr(relative.headers, "Location=") + 1, "Location="));

	const struct answer nowhere = ask("/redirect-nowhere", NULL);

	TEST_ASSERT_EQUAL_INT(302, nowhere.status);
	TEST_ASSERT_EQUAL_size_t(0, nowhere.size);
	TEST_ASSERT_NULL(strstr(nowhere.headers, "Location="));
}

int main(void)
{
	for (size_t i = 0; i < sizeof(data); i++) {
		data[i] = (char)(i * 31 + i / 251);
	}

	/* It runs until the end */

	port = http_server_start(data, sizeof(data));

	UNITY_BEGIN();
	RUN_TEST(test_status);
	RUN_TEST(test_part);
	RUN_TEST(test_kept_redirection);
	RUN_TEST(test_download);
	RUN_TEST(test_download_redirect);
	RUN_TEST(test_download_errors);
	RUN_TEST(test_download_invalid_urls);
	RUN_TEST(test_download_no_space);
	return UNITY_END();
}
