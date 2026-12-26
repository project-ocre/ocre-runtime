/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download_file() for Linux */

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/download.h>

#include "capture.h"
#include "fail_alloc.h"
#include "files.h"
#include "http_server.h"

/* Larger than the buffers of the sockets */
static char data[3 * 1024 * 1024 + 7];

static int port;
static int https_port;
static pid_t https_server;

void setUp(void)
{
	tmp_dir_create();
	tmp_mkdir("images");

	for (size_t i = 0; i < sizeof(data); i++) {
		data[i] = (char)(i * 31 + i / 251);
	}

	port = http_server_start(data, sizeof(data));
}

void tearDown(void)
{
	if (https_server > 0) {
		kill(https_server, SIGKILL);
		waitpid(https_server, NULL, 0);
		https_server = 0;
	}

	unsetenv("SSL_CERT_FILE");
	fail_alloc_stop();
	http_server_stop();
	tmp_dir_remove();
}

static int download(const char *path)
{
	char url[256];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);

	capture_start();
	int result = ocre_platform_download_file(url, tmp_path("images/a"), STDERR_FILENO);
	capture_stop();

	/* The user of the shell expects only the name of the image there */

	TEST_ASSERT_EQUAL_STRING("", captured_stdout);

	return result;
}

/* rmdir() only works if there is nothing in it, including hidden files */
static void assert_nothing_left(void)
{
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("images")));
	tmp_mkdir("images");
}

static void assert_downloaded(void)
{
	static char content[sizeof(data) + 1];

	FILE *f = fopen(tmp_path("images/a"), "rb");
	TEST_ASSERT_NOT_NULL(f);
	size_t size = fread(content, 1, sizeof(content), f);
	fclose(f);

	TEST_ASSERT_EQUAL(sizeof(data), size);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data, content, sizeof(data)));

	/* And nothing else */

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("images/a")));
	assert_nothing_left();
}

/* The server is in this process, and it can close its side of the connection a bit later */
static void assert_open_fds(int expected)
{
	for (int i = 0; i < 500 && count_open_fds() != expected; i++) {
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_INT(expected, count_open_fds());
}

static void test_download(void)
{
	int fds = count_open_fds();

	TEST_ASSERT_EQUAL_INT(0, download("/file"));
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	assert_downloaded();
	assert_open_fds(fds);
}

static void test_download_redirect(void)
{
	TEST_ASSERT_EQUAL_INT(0, download("/redirect"));
	assert_downloaded();
	TEST_ASSERT_EQUAL_INT(0, download("/redirect-absolute"));
	assert_downloaded();
}

/* These are special for the curl program, but not for us */
static void test_download_special_characters(void)
{
	TEST_ASSERT_EQUAL_INT(0, download("/file[1-2]{a,b}"));
	TEST_ASSERT_EQUAL_STRING("GET /file[1-2]{a,b} HTTP/1.1", http_server_last_request());
	assert_downloaded();
}

static void test_download_permissions(void)
{
	struct stat st;
	mode_t old = umask(0027);

	TEST_ASSERT_EQUAL_INT(0, download("/file"));
	TEST_ASSERT_EQUAL_HEX(0027, umask(old));
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("images/a"), &st));
	TEST_ASSERT_EQUAL_HEX(0640, st.st_mode & 0777);
}

/* The system crashed during the last download */
static void test_download_replaces_leftovers(void)
{
	static char leftover[sizeof(data) + 1000];

	tmp_write("images/.a", leftover, sizeof(leftover));

	TEST_ASSERT_EQUAL_INT(0, download("/file"));
	assert_downloaded();

	tmp_write("images/.a", leftover, sizeof(leftover));

	TEST_ASSERT_NOT_EQUAL_INT(0, download("/missing"));
	assert_nothing_left();
}

static void test_download_same_image_twice(void)
{
	/* As another process that downloads it */

	tmp_write("images/.a", "abc", 3);

	int fd = open(tmp_path("images/.a"), O_RDONLY | O_CLOEXEC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, flock(fd, LOCK_EX));

	TEST_ASSERT_NOT_EQUAL_INT(0, download("/file"));
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "still running"));
	TEST_ASSERT_FALSE(tmp_exists("images/a"));

	/* It was not modified */

	struct stat st;
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("images/.a"), &st));
	TEST_ASSERT_EQUAL_INT(3, st.st_size);

	/* It crashes */

	close(fd);

	TEST_ASSERT_EQUAL_INT(0, download("/file"));
	assert_downloaded();
}

static void test_download_errors(void)
{
	static const char *const paths[] = {"/missing", "/incomplete", "/redirect-local", "/redirect-nowhere"};
	int fds = count_open_fds();

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, download(paths[i]), paths[i]);
		TEST_ASSERT_NOT_EQUAL_MESSAGE('\0', captured_stderr[0], paths[i]);
		assert_nothing_left();
	}

	assert_open_fds(fds);
}

static void test_download_invalid_urls(void)
{
	static const char *const urls[] = {"", "file:///etc/passwd", "ftp://127.0.0.1/a", "--version", "http://"};

	for (size_t i = 0; i < sizeof(urls) / sizeof(urls[0]); i++) {
		capture_start();
		int result = ocre_platform_download_file(urls[i], tmp_path("images/a"), STDERR_FILENO);
		capture_stop();

		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, result, urls[i]);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, urls[i]);
		assert_nothing_left();
	}
}

static void test_download_without_directory(void)
{
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("images")));
	TEST_ASSERT_NOT_EQUAL(0, download("/file"));
	tmp_mkdir("images");
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
}

static void test_download_without_memory(void)
{
	fail_alloc_start(1);
	int result = download("/file");
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_NOT_EQUAL(0, result);
	assert_nothing_left();
}

/* Ctrl-C goes to the whole process group */
static void test_download_interrupted(void)
{
	char url[256];
	char path[512];
	int status;

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/stall", port);
	snprintf(path, sizeof(path), "%s", tmp_path("images/a"));

	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		setpgid(0, 0);
		/* With _exit(), this process would not be in the coverage report */

		exit(ocre_platform_download_file(url, path, STDERR_FILENO) ? 42 : 0);
	}

	for (int i = 0; i < 3000 && !strstr(http_server_last_request(), "/stall"); i++) {
		usleep(10000);
	}

	TEST_ASSERT_NOT_NULL(strstr(http_server_last_request(), "/stall"));
	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGINT));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(42, WEXITSTATUS(status));
	assert_nothing_left();
}

#if !__has_feature(thread_sanitizer)
static void run(const char *command)
{
	char text[1024];

	snprintf(text, sizeof(text), "cd '%s' && %s > openssl.txt 2>&1", tmp_dir, command);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(text), command);
}

/* A web server with a certificate for 127.0.0.1. It sends the files of the temporary directory as they are, so they
 * also have the headers of the response.
 */
static void https_server_start(void)
{
	int fds[2];
	char line[256];

	run("openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout server.key -out server.pem"
	    " -days 2 -subj /CN=test -addext subjectAltName=IP:127.0.0.1");

	TEST_ASSERT_EQUAL_INT(0, pipe(fds));
	https_server = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, https_server);

	if (!https_server) {
		dup2(fds[1], STDOUT_FILENO);
		dup2(open("/dev/null", O_RDWR), STDERR_FILENO);
		close(fds[0]);
		close(fds[1]);

		if (!chdir(tmp_dir)) {
			execlp("openssl", "openssl", "s_server", "-accept", "127.0.0.1:0", "-key", "server.key",
			       "-cert", "server.pem", "-HTTP", NULL);
		}

		_exit(1);
	}

	close(fds[1]);

	FILE *output = fdopen(fds[0], "r");
	TEST_ASSERT_NOT_NULL(output);

	https_port = 0;
	while (!https_port && fgets(line, sizeof(line), output)) {
		sscanf(line, "ACCEPT 127.0.0.1:%d", &https_port);
	}

	fclose(output);
	TEST_ASSERT_NOT_EQUAL_INT(0, https_port);
}

static int download_https(const char *path)
{
	char url[256];

	snprintf(url, sizeof(url), "https://127.0.0.1:%d%s", https_port, path);
	capture_start();
	int result = ocre_platform_download_file(url, tmp_path("images/a"), STDERR_FILENO);
	capture_stop();

	return result;
}

static void test_download_https(void)
{
	static char response[sizeof(data) + 256];

	int len = sprintf(response, "HTTP/1.0 200 OK\r\nContent-Length: %zu\r\n\r\n", sizeof(data));
	memcpy(response + len, data, sizeof(data));
	tmp_write("file", response, len + sizeof(data));

	https_server_start();

	/* The system does not trust this certificate */

	unsetenv("SSL_CERT_FILE");
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/file"));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "certificate"), captured_stderr);
	assert_nothing_left();

	/* This is the same as not to have it */

	setenv("SSL_CERT_FILE", "", 1);
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/file"));
	assert_nothing_left();

	setenv("SSL_CERT_FILE", tmp_path("missing.pem"), 1);
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/file"));
	assert_nothing_left();

	setenv("SSL_CERT_FILE", tmp_path("server.pem"), 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_https("/file"), captured_stderr);
	assert_downloaded();
}

/* Without encryption, anybody in the network could change the image */
static void test_download_https_redirect(void)
{
	char response[256];
	const char with_length[] = "HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r\nabc";
	const char without_length[] = "HTTP/1.0 200 OK\r\n\r\nabc";
	const char chunked[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n";

	https_server_start();
	setenv("SSL_CERT_FILE", tmp_path("server.pem"), 1);

	int len = sprintf(response, "HTTP/1.0 302 Found\r\nLocation: https://127.0.0.1:%d/file\r\n\r\n", https_port);
	tmp_write("redirect", response, len);
	tmp_write("file", with_length, strlen(with_length));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_https("/redirect"), captured_stderr);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("images/a")));

	/* Without a length, anybody in the network could have closed the connection before the end */

	tmp_write("file", without_length, strlen(without_length));
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/redirect"));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "does not tell the length"), captured_stderr);
	assert_nothing_left();

	/* Each part has its length, and the last one is empty */

	tmp_write("file", chunked, strlen(chunked));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_https("/redirect"), captured_stderr);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("images/a")));

	len = sprintf(response, "HTTP/1.0 302 Found\r\nLocation: http://127.0.0.1:%d/file\r\n\r\n", port);
	tmp_write("redirect", response, len);
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/redirect"));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "http"), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
	assert_nothing_left();
}
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_download);
	RUN_TEST(test_download_redirect);
	RUN_TEST(test_download_special_characters);
	RUN_TEST(test_download_permissions);
	RUN_TEST(test_download_replaces_leftovers);
	RUN_TEST(test_download_same_image_twice);
	RUN_TEST(test_download_errors);
	RUN_TEST(test_download_invalid_urls);
	RUN_TEST(test_download_without_directory);
	RUN_TEST(test_download_without_memory);
#if !__has_feature(thread_sanitizer)
	/* The thread sanitizer does not support a new process in a program with threads */

	RUN_TEST(test_download_interrupted);
	RUN_TEST(test_download_https);
	RUN_TEST(test_download_https_redirect);
#endif
	return UNITY_END();
}
