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

#include <ocre/platform/download.h>

#include "http_server.h"

#define DIRECTORY "/tmp/download"
#define FILE_PATH DIRECTORY "/a"
#define MESSAGES  "/tmp/messages"

/* Larger than the buffers of the sockets and of the download */
static char data[20 * 1024 + 7];

static int port;
static char messages[512];

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, mkdir(DIRECTORY, 0755));
}

/* rmdir() only works if there is nothing in it, including hidden files */
void tearDown(void)
{
	TEST_ASSERT_EQUAL_INT(0, rmdir(DIRECTORY));
}

static int download_url(const char *url)
{
	int fd = open(MESSAGES, O_RDWR | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	int rc = ocre_platform_download_file(url, FILE_PATH, fd);

	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
	ssize_t len = read(fd, messages, sizeof(messages) - 1);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, len);
	messages[len] = '\0';
	close(fd);

	return rc;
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
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download("/file"), messages);
	TEST_ASSERT_EQUAL_STRING("", messages);
	assert_downloaded();
}

void test_download_redirect(void)
{
	static const char *const paths[] = {"/redirect-absolute", "/redirect"};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(paths[i]), messages);
		assert_downloaded();
	}
}

/* The image already exists, and the system crashed during the last download */
void test_download_replaces_files(void)
{
	create_file(FILE_PATH);
	create_file(DIRECTORY "/.download");

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download("/file"), messages);
	assert_downloaded();
}

void test_download_errors(void)
{
	static const char *const paths[] = {"/missing", "/incomplete", "/redirect-local"};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, download(paths[i]), paths[i]);
		TEST_ASSERT_NOT_EQUAL_MESSAGE('\0', messages[0], paths[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, access(FILE_PATH, F_OK), paths[i]);
	}
}

void test_download_invalid_urls(void)
{
	static const char *const urls[] = {"", "file:///etc/passwd", "https://127.0.0.1/a", "http://"};

	for (size_t i = 0; i < sizeof(urls) / sizeof(urls[0]); i++) {
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, download_url(urls[i]), urls[i]);
		TEST_ASSERT_NOT_EQUAL_MESSAGE('\0', messages[0], urls[i]);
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
