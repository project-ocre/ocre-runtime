/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download_file() for NuttX. The server is in the same device. */

#include <fcntl.h>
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

static int download_url(const char *url)
{
	ocre_error_clear(&error);

	/* There is no progress to show, so it does not need a file for it */

	return ocre_platform_download_file(url, FILE_PATH, -1, &error);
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

static void create_file(const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(3, write(fd, "old", 3));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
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

/* The image already exists, and the system crashed during the last download */
void test_download_replaces_files(void)
{
	create_file(FILE_PATH);
	create_file(DIRECTORY "/.download");

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download("/file"), error.text);
	assert_downloaded();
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
	static const char invalid[] =
		"The URL is not valid. A valid one is, for example, http://example.com/image.wasm";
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

/* An image that is already there is the same after a download that fails */
void test_download_error_keeps_file(void)
{
	char content[8] = "";

	create_file(FILE_PATH);
	TEST_ASSERT_NOT_EQUAL_INT(0, download("/incomplete"));

	int fd = open(FILE_PATH, O_RDONLY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(3, read(fd, content, sizeof(content) - 1));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
	TEST_ASSERT_EQUAL_STRING("old", content);

	TEST_ASSERT_EQUAL_INT(0, unlink(FILE_PATH));
}

int main(void)
{
	for (size_t i = 0; i < sizeof(data); i++) {
		data[i] = (char)(i * 31 + i / 251);
	}

	/* It runs until the end */

	port = http_server_start(data, sizeof(data));

	UNITY_BEGIN();
	RUN_TEST(test_download);
	RUN_TEST(test_download_redirect);
	RUN_TEST(test_download_replaces_files);
	RUN_TEST(test_download_errors);
	RUN_TEST(test_download_invalid_urls);
	RUN_TEST(test_download_error_keeps_file);
	return UNITY_END();
}
