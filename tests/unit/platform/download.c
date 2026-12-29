/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download_file() for Linux */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/error.h>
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
static int proxy_socket;

/* How many times a file was written to the disk while the image did not exist yet */
static atomic_int synced;

int __real_fsync(int fd);

int __wrap_fsync(int fd)
{
	synced += !tmp_exists("images/a");

	return __real_fsync(fd);
}

/* Only clang has this. The coverage reports use gcc, without a sanitizer. */
#ifndef __has_feature
#define __has_feature(x) 0
#endif

/* The thread sanitizer does not support a new process in a program with threads */
#if __has_feature(thread_sanitizer)
#define NEEDS_PROCESSES() TEST_IGNORE_MESSAGE("The thread sanitizer does not support new processes here")
#else
#define NEEDS_PROCESSES()
#endif

void setUp(void)
{
	tmp_dir_create();
	tmp_mkdir("images");
	synced = 0;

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
	unsetenv("http_proxy");
	unsetenv("https_proxy");
	fail_alloc_stop();
	http_server_stop();
	tmp_dir_remove();
}

/* As the user sees it: there is only the progress before the reason */
static int download_url(const char *url)
{
	struct ocre_error error = {0};

	capture_start();
	int result = ocre_platform_download_file(url, tmp_path("images/a"), STDERR_FILENO, &error);

	if (error.code) {
		fprintf(stderr, "Failed to download '%s': %s\n", url, error.text);
	}

	capture_stop();

	const bool failed = error.code;

	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(failed, result != 0);

	return result;
}

static int download(const char *path)
{
	char url[256];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, path);

	int result = download_url(url);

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

	/* After a power failure, a file with the name of the image must have its content */

	TEST_ASSERT_EQUAL_INT(1, synced);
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
	/* The same text on all the systems, and not the one of libcurl */

	static const struct {
		const char *path;
		const char *reason;
	} cases[] = {
		{"/missing", "The server answered with the status 404"},
		{"/incomplete", "The answer of the server is not complete, or not valid"},
		{"/redirect-local", "Only http and https are supported"},
		{"/redirect-nowhere", "The server answered with the status 302"},
	};
	int fds = count_open_fds();

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char expected[256];

		snprintf(expected, sizeof(expected), "Failed to download 'http://127.0.0.1:%d%s': %s\n", port,
			 cases[i].path, cases[i].reason);
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, download(cases[i].path), cases[i].path);
		TEST_ASSERT_EQUAL_STRING(expected, captured_stderr);
		assert_nothing_left();
	}

	assert_open_fds(fds);
}

static void test_download_invalid_urls(void)
{
	static const struct {
		const char *url;
		const char *reason;
	} cases[] = {
		{"", "': The URL is not valid."},
		{"file:///etc/passwd", "': Only http and https are supported\n"},
		{"ftp://127.0.0.1/a", "': Only http and https are supported\n"},
		{"--version", "': "},
		{"http://", "': The URL is not valid."},
		{"http://user:password@nothing.invalid:81/a", "': Failed to find the address of 'nothing.invalid'\n"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int result = download_url(cases[i].url);

		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, result, cases[i].url);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, cases[i].url);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, cases[i].reason), captured_stderr);
		assert_nothing_left();
	}
}

static void test_download_no_server(void)
{
	http_server_stop();
	TEST_ASSERT_NOT_EQUAL(0, download("/file"));
	TEST_ASSERT_NOT_NULL_MESSAGE(
		strstr(captured_stderr, "/file': Failed to connect to '127.0.0.1': Connection refused\n"),
		captured_stderr);
	assert_nothing_left();
	port = http_server_start(data, sizeof(data));
}

static void test_download_no_space(void)
{
	const struct rlimit small = {.rlim_cur = 100000, .rlim_max = RLIM_INFINITY};
	const struct rlimit unlimited = {.rlim_cur = RLIM_INFINITY, .rlim_max = RLIM_INFINITY};

	/* Writing more than this to a file fails */

	signal(SIGXFSZ, SIG_IGN);
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &small));
	int result = download("/file");
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_FSIZE, &unlimited));

	TEST_ASSERT_NOT_EQUAL(0, result);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "/file': Failed to write the file: File too large\n"),
				     captured_stderr);
	assert_nothing_left();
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

static char temporary[512];
static atomic_int delivered;

/* The handler of the process that downloads. It is called when the download has cleaned up. */
static void remember_signal(int signal)
{
	const int error = errno;

	delivered = access(temporary, F_OK) ? signal : -1;
	errno = error;
}

/* Download in another process, and interrupt it. Ctrl-C goes to the whole process group. Returns how it ended. */
static int interrupt_download(bool has_handler)
{
	char url[256];
	char path[512];
	int status;
	struct stat st = {0};

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/stall", port);
	snprintf(path, sizeof(path), "%s", tmp_path("images/a"));
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/.a"));

	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		setpgid(0, 0);

		if (has_handler) {
			signal(SIGINT, remember_signal);
		}

		int failed = ocre_platform_download_file(url, path, STDERR_FILENO, NULL);

		/* With _exit(), this process would not be in the coverage report */

		exit(failed && delivered == SIGINT ? 42 : 1);
	}

	/* The first half of the data arrives, and then nothing more */

	for (int i = 0; i < 3000 && (stat(temporary, &st) || !st.st_size); i++) {
		usleep(10000);
	}

	TEST_ASSERT_GREATER_THAN(0, st.st_size);
	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGINT));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	assert_nothing_left();

	return status;
}

static void test_download_interrupted(void)
{
	NEEDS_PROCESSES();

	/* The signal is for the whole process: its handler is called too, after the download has failed */

	int status = interrupt_download(true);
	TEST_ASSERT_TRUE(WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(42, WEXITSTATUS(status));

	/* And without a handler, it ends the process, but only when nothing is left */

	status = interrupt_download(false);
	TEST_ASSERT_TRUE(WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(SIGINT, WTERMSIG(status));
}

struct job {
	pthread_t thread;
	char url[64];
	char path[512];
	int result;
};

static void *run_job(void *arg)
{
	struct job *job = arg;

	int messages = open("/dev/null", O_WRONLY | O_CLOEXEC);
	job->result = ocre_platform_download_file(job->url, job->path, messages, NULL);
	close(messages);

	return NULL;
}

/* The first download ends while the second one is running. The second one can still be interrupted, and only after it
 * does the process get its handler back.
 */
static void test_download_interrupted_in_threads(void)
{
	struct job first = {0}, second = {0};
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);
	struct sigaction action;
	struct stat st = {0};

	int listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
	TEST_ASSERT_EQUAL_INT(0, bind(listener, (struct sockaddr *)&address, len));
	TEST_ASSERT_EQUAL_INT(0, listen(listener, 1));
	TEST_ASSERT_EQUAL_INT(0, getsockname(listener, (struct sockaddr *)&address, &len));

	snprintf(first.url, sizeof(first.url), "http://127.0.0.1:%d/", ntohs(address.sin_port));
	snprintf(first.path, sizeof(first.path), "%s", tmp_path("images/b"));
	snprintf(second.url, sizeof(second.url), "http://127.0.0.1:%d/stall", port);
	snprintf(second.path, sizeof(second.path), "%s", tmp_path("images/a"));
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/.a"));

	delivered = 0;
	signal(SIGINT, remember_signal);

	/* The first one is running when it has connected, and the second one when it has some data */

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&first.thread, NULL, run_job, &first));
	int connection = accept(listener, NULL, NULL);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, connection);
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&second.thread, NULL, run_job, &second));

	for (int i = 0; i < 3000 && (stat(temporary, &st) || !st.st_size); i++) {
		usleep(10000);
	}

	TEST_ASSERT_GREATER_THAN(0, st.st_size);

	close(connection);
	close(listener);
	TEST_ASSERT_EQUAL_INT(0, pthread_join(first.thread, NULL));

	TEST_ASSERT_EQUAL_INT(0, kill(getpid(), SIGINT));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(second.thread, NULL));

	TEST_ASSERT_NOT_EQUAL_INT(0, first.result);
	TEST_ASSERT_NOT_EQUAL_INT(0, second.result);
	TEST_ASSERT_EQUAL_INT(SIGINT, delivered);
	assert_nothing_left();

	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGINT, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == remember_signal);
	signal(SIGINT, SIG_DFL);
}

/* The signal is for the process, so its handler is called also if the thread that downloads has it blocked */
static void test_download_interrupted_in_thread_without_signals(void)
{
	struct job job = {0};
	struct stat st = {0};
	sigset_t blocked, old;

	snprintf(job.url, sizeof(job.url), "http://127.0.0.1:%d/stall", port);
	snprintf(job.path, sizeof(job.path), "%s", tmp_path("images/a"));
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/.a"));

	delivered = 0;
	signal(SIGTERM, remember_signal);

	/* The new thread starts with the ones of this thread */

	sigemptyset(&blocked);
	sigaddset(&blocked, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, pthread_sigmask(SIG_BLOCK, &blocked, &old));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&job.thread, NULL, run_job, &job));
	TEST_ASSERT_EQUAL_INT(0, pthread_sigmask(SIG_SETMASK, &old, NULL));

	for (int i = 0; i < 3000 && (stat(temporary, &st) || !st.st_size); i++) {
		usleep(10000);
	}

	TEST_ASSERT_GREATER_THAN(0, st.st_size);
	TEST_ASSERT_EQUAL_INT(0, kill(getpid(), SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(job.thread, NULL));

	/* Any other thread can get it, so this could be a moment later */

	for (int i = 0; i < 500 && !delivered; i++) {
		usleep(10000);
	}

	signal(SIGTERM, SIG_DFL);

	TEST_ASSERT_NOT_EQUAL_INT(0, job.result);
	TEST_ASSERT_EQUAL_INT(SIGTERM, delivered);
	assert_nothing_left();
}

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

	return download_url(url);
}

static void test_download_https(void)
{
	static char response[sizeof(data) + 256];

	NEEDS_PROCESSES();

	int len = sprintf(response, "HTTP/1.0 200 OK\r\nContent-Length: %zu\r\n\r\n", sizeof(data));
	memcpy(response + len, data, sizeof(data));
	tmp_write("file", response, len + sizeof(data));

	https_server_start();

	/* The system does not trust this certificate */

	unsetenv("SSL_CERT_FILE");
	TEST_ASSERT_NOT_EQUAL_INT(0, download_https("/file"));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "': The certificate of '127.0.0.1' is not trusted\n"),
				     captured_stderr);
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

	NEEDS_PROCESSES();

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
	TEST_ASSERT_NOT_NULL_MESSAGE(
		strstr(captured_stderr, "': The server redirects from https to http, which is not allowed\n"),
		captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", http_server_last_request());
	assert_nothing_left();
}

/* Answer one request */
static void *run_proxy(void *arg)
{
	char request[1024];
	const char *answer = arg;
	const int s = accept(proxy_socket, NULL, NULL);

	if (read(s, request, sizeof(request)) <= 0 || write(s, answer, strlen(answer)) < 0) {
		abort();
	}

	close(s);

	return NULL;
}

/* The same text as on the other systems */
static void test_download_proxy_fails(void)
{
	static const struct {
		const char *url;
		const char *answer;
		const char *reason;
	} cases[] = {
		{"https://nothing.invalid/a", "HTTP/1.1 403 No\r\nContent-Length: 0\r\n\r\n",
		 "The proxy does not connect to 'nothing.invalid'"},
		{"https://nothing.invalid/a", "HTTP/1.1 407 No\r\nContent-Length: 0\r\n\r\n",
		 "The proxy needs another user or password"},
		{"http://nothing.invalid/a", "HTTP/1.1 407 No\r\nContent-Length: 0\r\n\r\n",
		 "The proxy needs another user or password"},
	};
	char url[64];
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);

	proxy_socket = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_EQUAL_INT(0, bind(proxy_socket, (const struct sockaddr *)&address, sizeof(address)));
	TEST_ASSERT_EQUAL_INT(0, listen(proxy_socket, 1));
	TEST_ASSERT_EQUAL_INT(0, getsockname(proxy_socket, (struct sockaddr *)&address, &len));
	snprintf(url, sizeof(url), "http://user:password@127.0.0.1:%d", ntohs(address.sin_port));
	unsetenv("no_proxy");
	unsetenv("NO_PROXY");
	setenv("http_proxy", url, 1);
	setenv("https_proxy", url, 1);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char expected[256];
		pthread_t thread;

		snprintf(expected, sizeof(expected), "Failed to download '%s': %s\n", cases[i].url, cases[i].reason);
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, run_proxy, (void *)cases[i].answer));
		TEST_ASSERT_NOT_EQUAL_INT(0, download_url(cases[i].url));
		TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
		TEST_ASSERT_EQUAL_STRING(expected, captured_stderr);
		assert_nothing_left();
	}

	close(proxy_socket);
}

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
	RUN_TEST(test_download_no_server);
	RUN_TEST(test_download_no_space);
	RUN_TEST(test_download_without_directory);
	RUN_TEST(test_download_without_memory);
	RUN_TEST(test_download_interrupted);
	RUN_TEST(test_download_interrupted_in_threads);
	RUN_TEST(test_download_interrupted_in_thread_without_signals);
	RUN_TEST(test_download_https);
	RUN_TEST(test_download_https_redirect);
	RUN_TEST(test_download_proxy_fails);
	return UNITY_END();
}
