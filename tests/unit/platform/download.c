/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download() for Linux */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <curl/curl.h>
#include <unity.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "capture.h"
#include "fail_alloc.h"
#include "files.h"
#include "http_server.h"
#include "worker.h"

/* Larger than the buffers of the sockets */
static char data[3 * 1024 * 1024 + 7];

static int port;
static int https_port;
static pid_t https_server;
static int proxy_socket;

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

/* What fits where the data goes. With 0, it is an error if there is any. */
static size_t space = SIZE_MAX;

/* What libcurl returns instead of its own result. Nobody has the time to wait for a server that is too slow. */
static CURLcode fake_result = CURLE_OK;

/* A connection was closed while something was written to it */
static bool closed_connection;

CURLcode __real_curl_easy_perform(CURL *curl);

CURLcode __wrap_curl_easy_perform(CURL *curl)
{
	if (closed_connection) {
		raise(SIGPIPE);
	}

	return fake_result == CURLE_OK ? __real_curl_easy_perform(curl) : fake_result;
}

/* Atomic. libcurl was told not to use the directory with the certificates of the system */
static bool no_directory;

/* All the options have a value of this size */
CURLcode __real_curl_easy_setopt(CURL *curl, CURLoption option, void *value);

CURLcode __wrap_curl_easy_setopt(CURL *curl, CURLoption option, void *value)
{
	if (option == CURLOPT_CAPATH && !value) {
		__atomic_store_n(&no_directory, true, __ATOMIC_SEQ_CST);
	}

	return __real_curl_easy_setopt(curl, option, value);
}

/* Another thread that starts a download while this one does. Atomic. */
static struct worker *second_thread;
static int initializing;

static int open_and_close(void *arg)
{
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(arg);

	ocre_platform_downloads_close(downloads);

	return downloads ? 0 : -1;
}

CURLcode __real_curl_global_init(long flags);

CURLcode __wrap_curl_global_init(long flags)
{
	struct worker *worker = __atomic_exchange_n(&second_thread, NULL, __ATOMIC_SEQ_CST);

	TEST_ASSERT_EQUAL_INT_MESSAGE(1, __atomic_add_fetch(&initializing, 1, __ATOMIC_SEQ_CST), "Two at once");

	if (worker) {
		worker_start(worker, open_and_close, NULL);
		TEST_ASSERT_TRUE(worker_wait_blocked(worker));
	}

	const CURLcode rc = __real_curl_global_init(flags);

	__atomic_sub_fetch(&initializing, 1, __ATOMIC_SEQ_CST);

	return rc;
}

/* libcurl uses all of them, and whoever runs this can have them */
static void remove_proxies(void)
{
	static const char *const names[] = {"http_proxy", "https_proxy", "HTTPS_PROXY", "all_proxy",
					    "ALL_PROXY",  "no_proxy",	 "NO_PROXY"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		unsetenv(names[i]);
	}
}

void setUp(void)
{
	remove_proxies();
	space = SIZE_MAX;
	fake_result = CURLE_OK;
	closed_connection = false;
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

/* As the user sees it: there is only the progress before the reason */
static int download_url(const char *url)
{
	struct ocre_error error = {0};

	capture_start();
	int result = download_file(url, tmp_path("images/a"), space, STDERR_FILENO, &error);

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

static void test_download_errors(void)
{
	/* The same text on all the systems, and not the one of libcurl */

	static const struct {
		const char *path;
		const char *reason;
		size_t space;
	} cases[] = {
		/* The text of these answers is not the file */
		{"/missing", "The server answered with the status 404", 0},
		{"/redirect-nowhere", "The server answered with the status 302", 0},
		{"/redirect-local", "Only http and https are supported", 0},
		{"/incomplete", "The answer of the server is not complete, or not valid", SIZE_MAX},
	};
	int fds = count_open_fds();

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char expected[256];

		snprintf(expected, sizeof(expected), "Failed to download 'http://127.0.0.1:%d%s': %s\n", port,
			 cases[i].path, cases[i].reason);
		space = cases[i].space;
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, download(cases[i].path), cases[i].path);
		TEST_ASSERT_EQUAL_STRING(expected, captured_stderr);
		assert_nothing_left();
	}

	assert_open_fds(fds);
}

/* Whoever has asked for the file only tries it again after some of them */
static void test_download_results(void)
{
	static const struct {
		CURLcode code;
		int result;
		const char *reason;
	} cases[] = {
		{CURLE_OPERATION_TIMEDOUT, OCRE_PLATFORM_DOWNLOAD_TOO_SLOW, "too slow, or does not answer"},
		{CURLE_GOT_NOTHING, OCRE_PLATFORM_DOWNLOAD_LOST, "not complete, or not valid"},
		{CURLE_RECV_ERROR, OCRE_PLATFORM_DOWNLOAD_LOST, "not complete, or not valid"},
		{CURLE_COULDNT_RESOLVE_HOST, -1, "Failed to find the address of '127.0.0.1'"},
		{CURLE_OUT_OF_MEMORY, -1, "Not enough memory"},
	};

	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_DOWNLOAD_LOST, download("/incomplete"));
	TEST_ASSERT_EQUAL_INT(-1, download("/missing"));

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		fake_result = cases[i].code;
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].result, download("/file"), cases[i].reason);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, cases[i].reason), captured_stderr);
	}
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

/* Whoever gets the data tells the reason, and it is the only one */
static void test_download_no_space(void)
{
	char url[64];
	struct ocre_error error = {0};

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/file", port);

	TEST_ASSERT_NOT_EQUAL(0, download_file(url, tmp_path("images/a"), 100000, -1, &error));
	TEST_ASSERT_EQUAL_STRING("No space left on device", error.text);
	ocre_error_clear(&error);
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
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/a"));

	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		setpgid(0, 0);

		if (has_handler) {
			signal(SIGINT, remember_signal);
		}

		int failed = download_file(url, path, SIZE_MAX, STDERR_FILENO, NULL);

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
	job->result = download_file(job->url, job->path, SIZE_MAX, messages, NULL);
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
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/a"));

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

	/* Two downloads at the same time do not change what happens with this one */

	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGPIPE, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == SIG_DFL);
}

/* It must not end the process, and nobody finds it later */
static void test_download_from_closed_connection(void)
{
	struct sigaction action;
	sigset_t signals;
	int messages = open("/dev/null", O_WRONLY | O_CLOEXEC);
	char url[64];

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);
	closed_connection = true;
	download_file(url, tmp_path("images/a"), SIZE_MAX, messages, NULL);
	close(messages);

	TEST_ASSERT_EQUAL_INT(0, sigpending(&signals));
	TEST_ASSERT_FALSE(sigismember(&signals, SIGPIPE));
	TEST_ASSERT_EQUAL_INT(0, pthread_sigmask(SIG_BLOCK, NULL, &signals));
	TEST_ASSERT_FALSE(sigismember(&signals, SIGPIPE));
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGPIPE, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == SIG_DFL);
}

/* As in a script that starts it in the background: Ctrl-C is for something else */
static void test_ignored_signal(void)
{
	struct sigaction action;

	signal(SIGINT, SIG_IGN);
	signal(SIGTERM, SIG_IGN);

	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(NULL);

	TEST_ASSERT_NOT_NULL(downloads);
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGINT, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == SIG_IGN);
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGTERM, NULL, &action));
	TEST_ASSERT_FALSE(action.sa_handler == SIG_IGN || action.sa_handler == SIG_DFL);
	ocre_platform_downloads_close(downloads);
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGINT, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == SIG_IGN);
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGTERM, NULL, &action));
	TEST_ASSERT_TRUE(action.sa_handler == SIG_IGN);
	signal(SIGINT, SIG_DFL);
	signal(SIGTERM, SIG_DFL);
}

/* The signal is for the process, so its handler is called also if the thread that downloads has it blocked */
static void test_download_interrupted_in_thread_without_signals(void)
{
	struct job job = {0};
	struct stat st = {0};
	sigset_t blocked, old;

	snprintf(job.url, sizeof(job.url), "http://127.0.0.1:%d/stall", port);
	snprintf(job.path, sizeof(job.path), "%s", tmp_path("images/a"));
	snprintf(temporary, sizeof(temporary), "%s", tmp_path("images/a"));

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
	__atomic_store_n(&no_directory, false, __ATOMIC_SEQ_CST);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_https("/file"), captured_stderr);
	assert_downloaded();
	TEST_ASSERT_TRUE(__atomic_load_n(&no_directory, __ATOMIC_SEQ_CST));
}

/* Some versions of libcurl do not allow this at the same time */
static void test_open_in_two_threads(void)
{
	struct worker worker;

	__atomic_store_n(&second_thread, &worker, __ATOMIC_SEQ_CST);
	TEST_ASSERT_EQUAL_INT(0, open_and_close(NULL));
	TEST_ASSERT_NULL(__atomic_load_n(&second_thread, __ATOMIC_SEQ_CST));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* A registry can have its own authority. The other certificates are still trusted, and it is only for this download. */
static void test_download_https_special_certificates(void)
{
	char url[256];
	char pem[4096] = "";
	char other[4096] = "";
	struct answer answer = {.status = -1};
	struct ocre_error error = {0};

	NEEDS_PROCESSES();

	tmp_write("file", "HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r\nabc", 41);
	https_server_start();
	run("openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout other.key -out other.pem"
	    " -days 2 -subj /CN=other");
	snprintf(url, sizeof(url), "https://127.0.0.1:%d/file", https_port);

	FILE *file = fopen(tmp_path("server.pem"), "r");
	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_GREATER_THAN(0, fread(pem, 1, sizeof(pem) - 1, file));
	fclose(file);
	file = fopen(tmp_path("other.pem"), "r");
	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_GREATER_THAN(0, fread(other, 1, sizeof(other) - 1, file));
	fclose(file);

	const struct {
		const char *certificates;
		const char *file;
		int expected;
	} cases[] = {
		{pem, "missing.pem", 0},  {NULL, "missing.pem", -1}, {other, "missing.pem", -1},
		{other, "server.pem", 0}, {pem, "other.pem", 0},
	};
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(&error);

	TEST_ASSERT_NOT_NULL(downloads);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_platform_request request = {
			.url = url,
			.certificates = cases[i].certificates,
			.status = &answer.status,
			.write = count_data,
			.arg = &answer,
			.messages = -1,
		};
		char message[16];

		snprintf(message, sizeof(message), "case %zu", i);
		setenv("SSL_CERT_FILE", tmp_path(cases[i].file), 1);
		answer.size = 0;
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].expected, ocre_platform_download(downloads, &request, &error),
					      message);
		TEST_ASSERT_EQUAL_size_t(cases[i].expected ? 0 : 3, answer.size);
		TEST_ASSERT_EQUAL_INT(cases[i].expected ? 0 : 200, answer.status);
		ocre_error_clear(&error);
	}

	ocre_platform_downloads_close(downloads);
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

/* A server that is not a proxy answers as one */
static void check_status_of_no_proxy(void)
{
	char url[64];
	char expected[128];
	pthread_t thread;
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);

	proxy_socket = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_EQUAL_INT(0, bind(proxy_socket, (const struct sockaddr *)&address, sizeof(address)));
	TEST_ASSERT_EQUAL_INT(0, listen(proxy_socket, 1));
	TEST_ASSERT_EQUAL_INT(0, getsockname(proxy_socket, (struct sockaddr *)&address, &len));
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/a", ntohs(address.sin_port));
	snprintf(expected, sizeof(expected), "Failed to download '%s': The server answered with the status 407\n", url);

	TEST_ASSERT_EQUAL_INT(0,
			      pthread_create(&thread, NULL, run_proxy, "HTTP/1.1 407 No\r\nContent-Length: 0\r\n\r\n"));
	TEST_ASSERT_NOT_EQUAL_INT(0, download_url(url));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
	TEST_ASSERT_EQUAL_STRING(expected, captured_stderr);
	assert_nothing_left();
	close(proxy_socket);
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

	/* Nobody listens there anymore. The user has to know that it is not the server that refuses. */

	for (int https = 0; https < 2; https++) {
		TEST_ASSERT_NOT_EQUAL_INT(
			0, download_url(https ? "https://nothing.invalid/a" : "http://nothing.invalid/a"));
		snprintf(url, sizeof(url), "127.0.0.1 port %d", ntohs(address.sin_port));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, url), captured_stderr);
		TEST_ASSERT_NULL_MESSAGE(strstr(captured_stderr, "password"), captured_stderr);
		TEST_ASSERT_NULL_MESSAGE(strstr(captured_stderr, "connect to 'nothing.invalid'"), captured_stderr);
		assert_nothing_left();
	}

	/* A server that does not need the proxy. Then it is the one that refuses, or that wants a login. */

	static const char *const variables[] = {"no_proxy", "NO_PROXY"};

	for (size_t i = 0; i < 2; i++) {
		unsetenv("no_proxy");
		setenv(variables[i], "example.com, 127.0.0.1", 1);
		snprintf(url, sizeof(url), "http://127.0.0.1:%d/a", ntohs(address.sin_port));
		TEST_ASSERT_NOT_EQUAL_INT(0, download_url(url));
		TEST_ASSERT_NOT_NULL_MESSAGE(
			strstr(captured_stderr, "Failed to connect to '127.0.0.1': Connection refused\n"),
			captured_stderr);
		assert_nothing_left();
	}

	check_status_of_no_proxy();
}

/* There is no proxy, so the user cannot correct it */
static void test_download_status_of_a_proxy(void)
{
	check_status_of_no_proxy();
}

/* Nobody reads the progress, for example because the terminal is suspended. This does not stop the download. */
static void test_download_with_full_terminal(void)
{
	static const char full[4096];
	int terminal[2];
	char url[64];

	terminal[0] = posix_openpt(O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, terminal[0]);
	TEST_ASSERT_EQUAL_INT(0, grantpt(terminal[0]));
	TEST_ASSERT_EQUAL_INT(0, unlockpt(terminal[0]));
	terminal[1] = open(ptsname(terminal[0]), O_RDWR | O_NOCTTY | O_NONBLOCK);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, terminal[1]);

	struct pollfd pfd = {.fd = terminal[1], .events = POLLOUT};

	/* The kernel takes it to the other end in the background. Then there is space again, until that is full. */

	do {
		while (write(terminal[1], full, sizeof(full)) > 0) {
		}
	} while (poll(&pfd, 1, 0));

	TEST_ASSERT_EQUAL_INT(0, fcntl(terminal[1], F_SETFL, O_RDWR));
	TEST_ASSERT_TRUE(isatty(terminal[1]));

	/* If it waits for the terminal, this ends the test */

	alarm(20);
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/file", port);
	TEST_ASSERT_EQUAL_INT(0, download_file(url, tmp_path("images/a"), SIZE_MAX, terminal[1], NULL));
	alarm(0);
	assert_downloaded();
	close(terminal[0]);
	close(terminal[1]);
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
	UNITY_BEGIN();
	RUN_TEST(test_status);
	RUN_TEST(test_part);
	RUN_TEST(test_kept_redirection);
	RUN_TEST(test_download);
	RUN_TEST(test_download_redirect);
	RUN_TEST(test_download_special_characters);
	RUN_TEST(test_download_errors);
	RUN_TEST(test_download_results);
	RUN_TEST(test_download_invalid_urls);
	RUN_TEST(test_download_no_server);
	RUN_TEST(test_download_no_space);
	RUN_TEST(test_download_interrupted);
	RUN_TEST(test_download_interrupted_in_threads);
	RUN_TEST(test_download_interrupted_in_thread_without_signals);
	RUN_TEST(test_download_from_closed_connection);
	RUN_TEST(test_ignored_signal);
	RUN_TEST(test_download_https);
	RUN_TEST(test_download_https_special_certificates);
	RUN_TEST(test_download_https_redirect);
	RUN_TEST(test_download_proxy_fails);
	RUN_TEST(test_open_in_two_threads);
	RUN_TEST(test_download_status_of_a_proxy);
	RUN_TEST(test_download_with_full_terminal);
	return UNITY_END();
}
