/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* ocre_platform_download() for Zephyr, with a fake HTTP client that behaves as the one of Zephyr */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>
#include <zephyr/net/http/client.h>

#include "capture.h"
#include "fail_alloc.h"
#include "fake_http.h"
#include "files.h"

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/x509_crt.h>
#include <zephyr/net/socket.h>
#include "fake_tls.h"
#endif

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#define WRONG_SCHEMA "': Only http and https are supported\n"
#else
#define WRONG_SCHEMA "': Only http is supported. This firmware has no https\n"
#endif

static int listener;
static int port;

/* Whoever runs the tests can have some too */
static void clear_proxies(void)
{
	unsetenv("http_proxy");
	unsetenv("https_proxy");
	unsetenv("no_proxy");
}

/* How much whoever gets the data can store */
static size_t max_size;

void setUp(void)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);

	max_size = SIZE_MAX;
	fake_no_place = 0;
	fake_second_address = false;
	tmp_dir_create();

	/* Nobody accepts the connections, so all the ones of a test have to fit in the queue */

	listener = socket(AF_INET, SOCK_STREAM, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
	TEST_ASSERT_EQUAL_INT(0, bind(listener, (struct sockaddr *)&address, len));
	TEST_ASSERT_EQUAL_INT(0, listen(listener, SOMAXCONN));
	TEST_ASSERT_EQUAL_INT(0, getsockname(listener, (struct sockaddr *)&address, &len));
	port = ntohs(address.sin_port);

	fake_answer = (struct fake_answer){.status = 200};
	fake_waits = 0;
	fake_silent_after = 0;
	fake_delay = 0;
	fake_slept = 0;
	clear_proxies();
}

void tearDown(void)
{
	fail_alloc_stop();
	clear_proxies();
	close(listener);
	tmp_dir_remove();
}

/* The thread of a server in this process. It has open files too, so it must end before they are counted */
static pthread_t server_thread;
static bool has_server_thread;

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

static int download_to(const char *url, const char *path)
{
	const int fds = count_open_fds();
	struct ocre_error error = {0};

	capture_start();
	int result = download_file(url, path, max_size, STDERR_FILENO, &error);
	capture_stop();

	if (has_server_thread) {
		has_server_thread = false;
		TEST_ASSERT_EQUAL_INT(0, pthread_join(server_thread, NULL));
	}

	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	TEST_ASSERT_EQUAL_INT(result != 0, error.code != OCRE_ERROR_NONE);

	/* The library writes nothing. This is what the user of the shell sees. */

	TEST_ASSERT_EQUAL_STRING("", captured_stderr);

	if (error.code) {
		sprintf(captured_stderr, "Failed to download '%s': %s\n", url, error.text);
	}

	ocre_error_clear(&error);

	return result;
}

static int download_url(const char *url)
{
	return download_to(url, tmp_path("a"));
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

/* There can only be one at a time. The first one is not disturbed. */
static int write_first(void *arg, const void *piece, size_t size)
{
	struct ocre_error error = {0};

	(void)piece;
	(void)size;
	TEST_ASSERT_NULL(ocre_platform_downloads_open(&error));
	TEST_ASSERT_EQUAL_STRING("Another download is still running", error.text);
	ocre_error_clear(&error);
	(*(int *)arg)++;

	return 0;
}

static void test_two_at_once(void)
{
	struct ocre_error error = {0};
	char url[64];
	int calls = 0;
	const struct ocre_platform_request request = {.url = url, .write = write_first, .arg = &calls, .messages = -1};

	fake_answer.parts = (const char *const[]){"abc", NULL};
	snprintf(url, sizeof(url), "http://127.0.0.1:%d/", port);

	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(&error);

	TEST_ASSERT_NOT_NULL(downloads);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_platform_download(downloads, &request, &error), error.text);
	ocre_platform_downloads_close(downloads);
	TEST_ASSERT_GREATER_THAN_INT(0, calls);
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

static void test_not_found(void)
{
	fake_answer.status = 404;

	/* The answer usually has a page that explains the error. It fits in one part, or it does not. */

	fake_answer.parts = (const char *const[]){"", NULL};
	assert_failed(download(), "/dir/file.wasm': The server answered with the status 404\n");
	fake_answer.parts = (const char *const[]){"Not found", NULL};
	assert_failed(download(), "404");
	fake_answer.parts = (const char *const[]){"Not", " found", NULL};
	assert_failed(download(), "404");
}

static void test_other_status(void)
{
	static const int statuses[] = {204, 300, 304, 403, 500, 503};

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

	static const char message[] = "/dir/file.wasm': The answer of the server is not complete, or not valid\n";

	fake_answer.parts = NULL;

	for (int i = 0; i < 3; i++) {
		const int result = download();

		assert_failed(result, message);
		TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_DOWNLOAD_LOST, result);
		fake_answer.result = -ECONNRESET;
		fake_answer.parts = i ? (const char *const[]){"abc", "def", NULL} : NULL;
	}
}

static void test_no_space(void)
{
	const char *const *const answers[] = {
		(const char *const[]){"abcdefgh", NULL},
		(const char *const[]){"abc", "defgh", NULL},
		(const char *const[]){"abcdefgh", "i", NULL},
	};

	/* Whoever gets the data tells the reason, and it is the only one */

	max_size = 4;

	for (size_t i = 0; i < sizeof(answers) / sizeof(answers[0]); i++) {
		fake_answer.parts = answers[i];
		assert_failed(download(), "/dir/file.wasm': No space left on device\n");
	}
}

static void test_no_server(void)
{
	close(listener);

	const int result = download();

	assert_failed(result, "/dir/file.wasm': Failed to connect to '127.0.0.1': Connection refused\n");
	TEST_ASSERT_EQUAL_INT(-1, result);
	listener = -1;
}

/* A connection that has ended keeps its place for a moment. The error of Zephyr is then "No such file or directory",
 * which nobody understands.
 */
static void test_no_place_for_a_connection(void)
{
	fake_answer.parts = (const char *const[]){"abc", NULL};
	fake_no_place = 3;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), captured_stderr);
	TEST_ASSERT_EQUAL_INT(0, fake_no_place);
	TEST_ASSERT_EQUAL_INT(3 * 50, fake_slept);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* Nobody waits forever, also if the server has several addresses */

	fake_slept = 0;
	fake_second_address = true;
	fake_no_place = 1000;
	assert_failed(download(), "': All the connections of this firmware are in use. Try again later, or increase "
				  "CONFIG_NET_MAX_CONTEXTS and CONFIG_NET_MAX_CONN\n");
	TEST_ASSERT_EQUAL_INT(5000, fake_slept);
}

/* A slow download has all the time that it needs. Only a server that sends nothing ends it. */
static void test_no_limit_for_the_whole_download(void)
{
	fake_answer.parts = (const char *const[]){"abc", "def", "ghi", NULL};

	TEST_ASSERT_EQUAL_INT(0, download());

	/* The limit of the HTTP client is for sending the request. After that, it always finds something to read. */

	TEST_ASSERT_EQUAL_INT(60000, fake_timeout);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* So the download waits by itself, before the HTTP client does it: for the answer, and for each part */

	TEST_ASSERT_EQUAL_INT(3, fake_waits);

	for (int i = 1; i <= 3; i++) {
		fake_waits = 0;
		fake_silent_after = i;

		const int result = download();

		assert_failed(result, "The server is too slow, or does not answer");
		TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_DOWNLOAD_TOO_SLOW, result);
		TEST_ASSERT_EQUAL_INT(i, fake_waits);
	}
}

/* The server is connected, but does not take the request */
static void test_request_is_not_read(void)
{
	fake_answer.result = -ETIMEDOUT;

	const int result = download();

	assert_failed(result, "The server is too slow, or does not answer");
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_DOWNLOAD_TOO_SLOW, result);
}

/* But a server that only sends a byte from time to time must not keep the thread forever */
static void test_too_slow(void)
{
	char part[101];

	/* The fake server sends 20 more bytes with each part */

	fake_answer.parts = (const char *const[]){"a", "b", "c", "d", NULL};
	fake_delay = 30;
	assert_failed(download(), "The server is too slow, or does not answer");
	TEST_ASSERT_EQUAL_INT(2, fake_waits);

	/* This one is also slow, but it sends more than one byte per second */

	memset(part, 'a', sizeof(part) - 1);
	part[sizeof(part) - 1] = '\0';
	fake_answer.parts = (const char *const[]){part, part, part, part, NULL};
	fake_waits = 0;
	fake_delay = 59;
	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_INT(4, fake_waits);
}

/* The HTTP client gives each chunk alone, also if several are in its buffer. If the download waits although the next
 * one is already there, and the server keeps the connection open, it waits for something that never comes.
 */
static void test_chunks(void)
{
	static const char body[] = "3\r\nabc\r\n02;x=1\r\nde\r\n1\r\nf\r\nA\r\n0123456789\r\n0\r\n\r\n";
	char first[sizeof(body)], second[sizeof(body)];

	/* Everything at once: it only waits for the answer. After that, this server sends nothing. */

	fake_answer.chunked = true;
	fake_answer.parts = (const char *const[]){body, NULL};
	fake_silent_after = 2;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), captured_stderr);
	TEST_ASSERT_EQUAL_INT(1, fake_waits);
	assert_content("abcdef0123456789");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* In two parts, which can be cut anywhere: it waits once more, and also finds out if the second one never
	 * comes. Without this, the HTTP client would wait for it, without a limit.
	 */

	fake_answer.parts = (const char *const[]){first, second, NULL};

	for (size_t len = 1; len < strlen(body); len++) {
		snprintf(first, len + 1, "%s", body);
		snprintf(second, sizeof(second), "%s", body + len);

		fake_waits = 0;
		fake_silent_after = 3;
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), first);
		TEST_ASSERT_EQUAL_INT_MESSAGE(2, fake_waits, first);
		assert_content("abcdef0123456789");
		TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

		fake_waits = 0;
		fake_silent_after = 2;
		assert_failed(download(), "The server is too slow, or does not answer");
	}
}

/* A server with several sites needs the port to know which one it is */
static void test_host_header(void)
{
	char expected[32];

	fake_answer.parts = (const char *const[]){"abc", NULL};
	snprintf(expected, sizeof(expected), "127.0.0.1:%d", port);

	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_STRING(expected, fake_host);
}

static void test_url_parts(void)
{
	static const struct {
		const char *end;
		const char *request;
	} cases[] = {
		{"", "127.0.0.1 /"},
		{"?a=1", "127.0.0.1 /?a=1"},
		{"/a?b=1#part", "127.0.0.1 /a?b=1"},
		{"#part", "127.0.0.1 /"},
	};

	fake_answer.parts = (const char *const[]){"abc", NULL};

	/* What is after # is only for the browser, and without a path it is the first page, as on Linux */

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char url[64];

		snprintf(url, sizeof(url), "http://127.0.0.1:%d%s", port, cases[i].end);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url(url), captured_stderr);
		TEST_ASSERT_EQUAL_STRING(cases[i].request, fake_request);
		TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));
	}
}

/* A name can have several addresses, of both families. The first one that answers is used. Then it does not matter why
 * the others did not.
 */
static void test_addresses(void)
{
	struct sockaddr_in6 address = {.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_LOOPBACK_INIT};
	socklen_t len = sizeof(address);
	char url[64];

	fake_answer.parts = (const char *const[]){"abc", NULL};

	/* The server of this test only has 127.0.0.1 */

	snprintf(url, sizeof(url), "http://localhost:%d/a", port);
	TEST_ASSERT_EQUAL_INT(0, download_url(url));
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* And this one only ::1 */

	const struct addrinfo hints = {.ai_family = AF_INET6, .ai_socktype = SOCK_STREAM};
	struct addrinfo *found = NULL;

	int other = socket(AF_INET6, SOCK_STREAM, 0);
	if (other < 0 || bind(other, (struct sockaddr *)&address, len) ||
	    getaddrinfo("localhost", NULL, &hints, &found)) {
		if (other >= 0) {
			close(other);
		}

		TEST_IGNORE_MESSAGE("This computer has no IPv6, or localhost has no such address");
	}

	freeaddrinfo(found);

	TEST_ASSERT_EQUAL_INT(0, listen(other, SOMAXCONN));
	TEST_ASSERT_EQUAL_INT(0, getsockname(other, (struct sockaddr *)&address, &len));

	snprintf(url, sizeof(url), "http://localhost:%d/a", ntohs(address.sin6_port));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url(url), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* The address itself needs brackets in the URL, and also in the Host header */

	snprintf(url, sizeof(url), "http://[::1]:%d/a", ntohs(address.sin6_port));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url(url), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_EQUAL_STRING_LEN(url + strlen("http://"), fake_host, strlen(fake_host));
	TEST_ASSERT_EQUAL_STRING("[::1] /a", fake_request);
	close(other);
}

static void test_invalid_urls(void)
{
	static const struct {
		const char *url;
		const char *message;
	} cases[] = {
		{"127.0.0.1/a", "The URL is not valid"},
		{"http:///a", "The URL is not valid"},
		{"http://127.0.0.1:123456/a", "The URL is not valid"},
		{"ftp://127.0.0.1/a", WRONG_SCHEMA},
		{"h://127.0.0.1/a", WRONG_SCHEMA},
		{"httpss://127.0.0.1/a", WRONG_SCHEMA},
		{"http://nothing.invalid/a", "Failed to find the address of 'nothing.invalid'\n"},
#ifndef CONFIG_OCRE_DOWNLOAD_HTTPS
		{"https://127.0.0.1/a", WRONG_SCHEMA},
#endif
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		assert_failed(download_url(cases[i].url), cases[i].message);
	}
}

static void test_schema_in_capital_letters(void)
{
	char url[64];

	fake_answer.parts = (const char *const[]){"abc", NULL};
	snprintf(url, sizeof(url), "HTTP://127.0.0.1:%d/a", port);
	TEST_ASSERT_EQUAL_INT(0, download_url(url));
	assert_content("abc");
}

static const struct fake_answer image = {.status = 200, .parts = (const char *const[]){"abc", NULL}};

/* Answer with this Location, and then with the image. There is also a text, which must not be in the file. */
static void redirect_to(const char *location)
{
	static char headers[8192];
	static const char *const text[] = {"Moved", " to another place", NULL};

	snprintf(headers, sizeof(headers), "Server:fake\nLocation:%s\nX-Other:value\n", location);
	fake_answer = (struct fake_answer){
		.status = 302,
		.headers = headers,
		.parts = text,
		.next = &image,
	};
	fake_requests = 0;
}

static void test_redirection(void)
{
	static const int statuses[] = {301, 302, 303, 307, 308};

	for (size_t i = 0; i < sizeof(statuses) / sizeof(statuses[0]); i++) {
		/* The headers can be cut anywhere, also in the name */

		for (size_t part = 0; part <= 60; part++) {
			char location[64];

			snprintf(location, sizeof(location), "http://127.0.0.1:%d/other?a=1&b=:/#fragment", port);
			redirect_to(location);
			fake_answer.status = statuses[i];
			fake_answer.headers_part = part;

			TEST_ASSERT_EQUAL_INT(0, download());
			TEST_ASSERT_EQUAL_STRING("", captured_stderr);
			TEST_ASSERT_EQUAL_INT(2, fake_requests);
			TEST_ASSERT_EQUAL_STRING("127.0.0.1 /other?a=1&b=:/", fake_request);
			assert_content("abc");
		}
	}

	/* The text can also arrive together with the headers, or not at all */

	redirect_to("/other");
	fake_answer.parts = (const char *const[]){"Moved", NULL};
	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abc");
	redirect_to("/other");
	fake_answer.parts = (const char *const[]){"", NULL};
	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abc");
}

static void test_redirection_relative(void)
{
	static const struct {
		const char *location;
		const char *path;
	} cases[] = {
		{"/", "/"},
		{"/x/y", "/x/y"},
		{"x", "/a/b/x"},
		{"x/y?z=../w", "/a/b/x/y?z=../w"},
		{"./x", "/a/b/x"},
		{"../x", "/a/x"},
		{"../../x", "/x"},
		{"../../../x", "/x"},
		{".././../x", "/x"},
		{"..x", "/a/b/..x"},
		{"?other=/", "/a/b/c?other=/"},
		{"x?time=1:2", "/a/b/x?time=1:2"},
		{"//127.0.0.1/x", "/x"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char url[128];
		char location[128];
		char expected[128];

		/* The last one needs the port of the server of this test */

		snprintf(location, sizeof(location), "%s", cases[i].location);
		if (!strncmp(location, "//", 2)) {
			snprintf(location, sizeof(location), "//127.0.0.1:%d/x", port);
		}

		redirect_to(location);
		snprintf(url, sizeof(url), "http://127.0.0.1:%d/a/b/c?query=/d/", port);
		snprintf(expected, sizeof(expected), "127.0.0.1 %s", cases[i].path);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url(url), cases[i].location);
		TEST_ASSERT_EQUAL_STRING(expected, fake_request);
		TEST_ASSERT_EQUAL_INT(2, fake_requests);
	}
}

static void test_redirection_headers(void)
{
	static const struct {
		const char *headers;
		const char *path; /* NULL if there is no Location */
	} cases[] = {
		{"location:/a\n", "/a"},
		{"LOCATION:/a\nLocation:/b\n", "/a"},
		{"Locations:/x\nLocation:/a\nLoc:/y\n", "/a"},
		{"", NULL},
		{"Location:\n", NULL},
		{"Content-Location:/x\nLocation-X:/y\nLoc:/z\nLocatio:n\n", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		for (size_t part = 0; part < 20; part++) {
			char expected[64];

			fake_answer = (struct fake_answer){.status = 301,
							   .headers = cases[i].headers,
							   .headers_part = part,
							   .parts = image.parts,
							   .next = &image};
			fake_requests = 0;
			int result = download();

			if (cases[i].path) {
				TEST_ASSERT_EQUAL_INT_MESSAGE(0, result, captured_stderr);
				snprintf(expected, sizeof(expected), "127.0.0.1 %s", cases[i].path);
				TEST_ASSERT_EQUAL_STRING(expected, fake_request);
				TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));
			} else {
				assert_failed(result, "The server answered with the status 301");
				TEST_ASSERT_EQUAL_INT(1, fake_requests);
			}
		}
	}

	/* This is only for the redirections */

	fake_answer = image;
	fake_answer.headers = "Location:/other\n";
	fake_requests = 0;
	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_INT(1, fake_requests);
	assert_content("abc");
}

static void test_redirection_long(void)
{
	char location[2050];

	memset(location, 'x', sizeof(location));
	location[0] = '/';
	location[2048] = '\0';

	redirect_to(location);
	fake_answer.headers_part = 236;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), captured_stderr);
	TEST_ASSERT_EQUAL_STRING(location, fake_request + strlen("127.0.0.1 "));
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	location[2048] = 'x';
	location[2049] = '\0';

	for (size_t part = 0; part < 300; part += 100) {
		redirect_to(location);
		fake_answer.headers_part = part;
		assert_failed(download(), "too long. The maximum is 2048 characters");
		TEST_ASSERT_EQUAL_INT(1, fake_requests);
	}
}

static void test_redirection_refused(void)
{
	static const struct {
		const char *location;
		const char *message;
	} cases[] = {
		{"ftp://127.0.0.1/a", WRONG_SCHEMA},
		{"file:///etc/passwd", WRONG_SCHEMA},
		{"/with a space", "The URL is not valid"},
#ifndef CONFIG_OCRE_DOWNLOAD_HTTPS
		{"https://127.0.0.1/a", WRONG_SCHEMA},
#endif
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		redirect_to(cases[i].location);
		assert_failed(download(), cases[i].message);
		TEST_ASSERT_EQUAL_INT(1, fake_requests);
	}
}

static void test_redirection_limit(void)
{
	struct fake_answer answers[11];

	redirect_to("/again");

	for (int i = 0; i < 11; i++) {
		answers[i] = fake_answer;
		answers[i].next = i < 10 ? &answers[i + 1] : &image;
	}

	/* 10 are fine, and one more is not */

	fake_answer = answers[1];
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), captured_stderr);
	TEST_ASSERT_EQUAL_INT(11, fake_requests);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	fake_answer = answers[0];
	fake_requests = 0;
	assert_failed(download(), "Too many redirections. The maximum is 10");
	TEST_ASSERT_EQUAL_INT(11, fake_requests);
}

static void test_redirection_without_memory(void)
{
	/* Each allocation of a download with a redirection */

	bool failed = true;

	for (int i = 1; failed; i++) {
		redirect_to("/other");
		fail_alloc_start(i);
		int result = download();
		failed = fail_alloc_stop();

		if (failed) {
			assert_failed(result, "': Not enough memory\n");
		} else {
			TEST_ASSERT_EQUAL_INT(0, result);
			TEST_ASSERT_GREATER_THAN_INT(6, i);
		}
	}
}

/* The variables of a proxy at the address of the test */
static void set_proxy(const char *login)
{
	char proxy[64];

	snprintf(proxy, sizeof(proxy), "http://%s127.0.0.1:%d", login, port);
	TEST_ASSERT_EQUAL_INT(0, setenv("http_proxy", proxy, 1));
	TEST_ASSERT_EQUAL_INT(0, setenv("https_proxy", proxy, 1));
}

/* It gets the complete URL, and looks for the server itself */
static void test_proxy(void)
{
	set_proxy("");
	fake_answer.parts = (const char *const[]){"abc", NULL};
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url("http://missing.invalid:81/a?b#c"), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("missing.invalid http://missing.invalid:81/a?b", fake_request);
	TEST_ASSERT_EQUAL_STRING("missing.invalid:81", fake_host);
	TEST_ASSERT_EQUAL_STRING("", fake_header);
	assert_content("abc");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	set_proxy("me:secret@");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_url("http://missing.invalid/a"), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("Proxy-Authorization: Basic bWU6c2VjcmV0", fake_header);

	/* This server does not need it */

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));
	TEST_ASSERT_EQUAL_INT(0, setenv("no_proxy", "127.0.0.1", 1));
	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_STRING("127.0.0.1 /dir/file.wasm", fake_request);
	TEST_ASSERT_EQUAL_STRING("", fake_header);
}

static void test_proxy_fails(void)
{
	set_proxy("");

	/* The proxy does not want us. Without one, this status has no meaning. */

	fake_answer = (struct fake_answer){.status = 407, .parts = (const char *const[]){"text", NULL}};
	assert_failed(download_url("http://missing.invalid/a"), "': The proxy needs another user or password\n");
	TEST_ASSERT_EQUAL_INT(0, setenv("no_proxy", "*", 1));
	assert_failed(download(), "': The server answered with the status 407\n");
	TEST_ASSERT_EQUAL_INT(0, unsetenv("no_proxy"));

	/* What is wrong is the proxy, and not the server */

	close(listener);
	listener = -1;
	assert_failed(download_url("http://missing.invalid/a"),
		      "': Failed to connect to '127.0.0.1': Connection refused\n");
	TEST_ASSERT_EQUAL_INT(0, setenv("http_proxy", "ftp://user:secret@x", 1));
	assert_failed(download_url("http://missing.invalid/a"), "': The proxy in 'http_proxy' is not valid.");
	TEST_ASSERT_NULL(strstr(captured_stderr, "secret"));
}

/* What a program gets that wants to know more than the file */
struct answer {
	int status;
	size_t size;
	char headers[4096];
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

static int ask(const struct ocre_platform_request *request)
{
	struct ocre_error error = {0};
	struct ocre_platform_downloads *downloads = ocre_platform_downloads_open(&error);

	TEST_ASSERT_NOT_NULL(downloads);

	const int ret = ocre_platform_download(downloads, request, &error);

	TEST_ASSERT_EQUAL_INT(!ret, !error.code);
	ocre_error_clear(&error);
	ocre_platform_downloads_close(downloads);

	return ret;
}

static struct answer ask_for(const char *header)
{
	char url[64];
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
	};

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/a/b", port);
	TEST_ASSERT_EQUAL_INT(0, ask(&request));

	return answer;
}

/* The status and the headers are the answer, and the text that comes with an error is not the file */
static void test_status(void)
{
	for (size_t part = 0; part < 12; part++) {
		fake_answer = (struct fake_answer){.status = 401,
						   .headers = "Date:x\nWWW-Authenticate:Bearer realm=\"x\"\nX:y\n",
						   .headers_part = part,
						   .parts = (const char *const[]){"denied", NULL}};

		const struct answer answer = ask_for(NULL);

		TEST_ASSERT_EQUAL_INT(401, answer.status);
		TEST_ASSERT_EQUAL_size_t(0, answer.size);
		TEST_ASSERT_EQUAL_STRING("Date=x;WWW-Authenticate=Bearer realm=\"x\";X=y;", answer.headers);
		TEST_ASSERT_EQUAL_STRING("X-Test: 1", fake_header);
	}

	fake_answer = (struct fake_answer){.status = 200, .parts = (const char *const[]){"abc", NULL}};

	const struct answer answer = ask_for("Authorization: Bearer abc");

	TEST_ASSERT_EQUAL_INT(200, answer.status);
	TEST_ASSERT_EQUAL_size_t(3, answer.size);
	TEST_ASSERT_EQUAL_STRING("X-Test: 1\nAuthorization: Bearer abc", fake_header);
}

static void test_part_of_a_file(void)
{
	fake_answer = (struct fake_answer){.status = 206, .parts = (const char *const[]){"c", NULL}};

	const struct answer answer = ask_for("Range: bytes=2-");

	TEST_ASSERT_EQUAL_INT(206, answer.status);
	TEST_ASSERT_EQUAL_size_t(1, answer.size);

	/* If nobody asked for a part, the file is not complete */

	assert_failed(download(), "': The server answered with the status 206\n");
}

/* The names and the values come from the server, so they can have any length */
static void test_long_headers(void)
{
	static char headers[3 * 2048];

	strcpy(headers, "A-Name-That-Is-Longer-Than-All-Others:x\nLong:");
	memset(headers + strlen(headers), 'v', 2049);
	strcat(headers, "\nLast:");
	memset(headers + strlen(headers), 'l', 2048);
	strcat(headers, "\n");

	for (size_t part = 7; part < 9; part++) {
		fake_answer = (struct fake_answer){.status = 404,
						   .headers = headers,
						   .headers_part = part,
						   .parts = (const char *const[]){"", NULL}};

		const struct answer answer = ask_for(NULL);

		TEST_ASSERT_EQUAL_INT(404, answer.status);
		TEST_ASSERT_EQUAL_size_t(strlen("Last=;") + 2048, strlen(answer.headers));
	}
}

static void test_kept_redirection(void)
{
	char expected[64];

	snprintf(expected, sizeof(expected), "Location=http://127.0.0.1:%d/a/c;", port);
	redirect_to("c");

	const struct answer answer = ask_for("Authorization: Bearer abc");

	TEST_ASSERT_EQUAL_INT(302, answer.status);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(answer.headers, expected), answer.headers);
	TEST_ASSERT_EQUAL_size_t(0, answer.size);
}

static void test_status_without_memory(void)
{
	char url[64];
	bool failed = true;
	struct answer answer;
	const char *const headers[] = {"X-Test: 1", NULL};
	const struct ocre_platform_request request = {
		.url = url,
		.headers = headers,
		.status = &answer.status,
		.write = count_data,
		.header = add_header,
		.arg = &answer,
	};

	snprintf(url, sizeof(url), "http://127.0.0.1:%d/a", port);

	for (int i = 1; failed; i++) {
		answer = (struct answer){.status = -1};
		fake_answer = (struct fake_answer){
			.status = 401, .headers = "A:b\nC:d\n", .parts = (const char *const[]){"", NULL}};
		fail_alloc_start(i);

		const int ret = ask(&request);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, ret);
		TEST_ASSERT_TRUE(failed || !strcmp("A=b;C=d;", answer.headers));
	}
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
static int download_https(void)
{
	char url[64];

	snprintf(url, sizeof(url), "https://127.0.0.1:%d/dir/file.wasm", port);
	fake_request[0] = '\0';

	return download_url(url);
}

static void test_https(void)
{
	fake_tls = (struct fake_tls){0};
	fake_answer.parts = (const char *const[]){"abc", NULL};

	/* Also the second time, when Zephyr already has the certificates */

	for (int i = 1; i <= 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, download_https());
		TEST_ASSERT_EQUAL_STRING("", captured_stderr);
		TEST_ASSERT_EQUAL_STRING("127.0.0.1 /dir/file.wasm", fake_request);
		assert_content("abc");

		TEST_ASSERT_EQUAL_INT(i, fake_tls.handshakes);
		TEST_ASSERT_EQUAL_INT(IPPROTO_TLS_1_3, fake_tls.protocol);
		TEST_ASSERT_EQUAL_INT(TLS_PEER_VERIFY_REQUIRED, fake_tls.verify);
		TEST_ASSERT_EQUAL_STRING("127.0.0.1", fake_tls.hostname);
	}

	/* The ones from the build */

	TEST_ASSERT_EQUAL_size_t(3, fake_tls.certificates_len);
	TEST_ASSERT_EQUAL_STRING("CA", fake_tls.certificates);

	/* And nothing of this for http */

	const int waits = fake_tls.waits;

	TEST_ASSERT_EQUAL_INT(0, download());
	TEST_ASSERT_EQUAL_INT(2, fake_tls.handshakes);
	TEST_ASSERT_EQUAL_INT(waits, fake_tls.waits);
}

static void test_https_certificates_of_the_application(void)
{
	static const char certificates[] = "application";

	fake_answer.parts = (const char *const[]){"abc", NULL};
	fake_tls = (struct fake_tls){.certificates = certificates, .tag = CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG};
	TEST_ASSERT_EQUAL_INT(0, download_https());
	TEST_ASSERT_EQUAL_PTR(certificates, fake_tls.certificates);

	/* It is the same if there are none at all */

	fake_tls.tag++;
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));
	assert_failed(download_https(), "no trusted certificates");
	TEST_ASSERT_EQUAL_STRING("", fake_request);
}

/* A registry can have its own authority, only for its downloads */
static void test_https_special_certificates(void)
{
	static const char special[] = "special";
	struct answer answer = {.status = -1};
	const struct ocre_platform_request request = {
		.url = "https://localhost/a",
		.certificates = special,
		.status = &answer.status,
		.write = count_data,
		.arg = &answer,
	};

	/* Together with the ones of the build, and also if there are none */

	for (int tags = 2; tags; tags--) {
		fake_answer.parts = (const char *const[]){"abc", NULL};
		fake_tls = (struct fake_tls){.certificates = tags == 2 ? "all" : "other",
					     .tag = CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG + (tags == 2 ? 0 : 5)};
		fake_tls.error = ECONNABORTED;
		TEST_ASSERT_LESS_THAN_INT(0, ask(&request));
		TEST_ASSERT_EQUAL_INT(tags, fake_tls.tags);
		TEST_ASSERT_EQUAL_PTR(special, fake_tls.last_special);
		TEST_ASSERT_NULL(fake_tls.special);
	}
}

static void test_https_certificate_not_accepted(void)
{
	static const struct {
		uint32_t problems;
		const char *message;
	} cases[] = {
		{MBEDTLS_X509_BADCERT_NOT_TRUSTED, "The certificate of '127.0.0.1' is not trusted"},
		{MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_CN_MISMATCH, "is not trusted"},
		{MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_CN_MISMATCH, "has expired"},
		{MBEDTLS_X509_BADCERT_CN_MISMATCH, "is not for '127.0.0.1'"},
		{MBEDTLS_X509_BADCERT_EXPIRED, "has expired"},
		{MBEDTLS_X509_BADCERT_FUTURE, "is not valid yet"},
		{0x8000, "is not accepted: 0x8000"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		fake_tls = (struct fake_tls){.problems = cases[i].problems};
		assert_failed(download_https(), cases[i].message);

		/* Nothing was sent */

		TEST_ASSERT_EQUAL_STRING("", fake_request);
	}
}

/* The HTTP client must never wait if the server is gone */
static void test_https_connection_lost(void)
{
	fake_answer.parts = (const char *const[]){"abc", "def", "ghi", NULL};

	fake_tls = (struct fake_tls){0};
	TEST_ASSERT_EQUAL_INT(0, download_https());
	TEST_ASSERT_EQUAL_INT(3, fake_tls.waits);
	assert_content("abcdefghi");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	for (int i = 1; i <= 3; i++) {
		fake_tls = (struct fake_tls){.closed_after = i};
		assert_failed(download_https(), "The answer of the server is not complete, or not valid");
		TEST_ASSERT_EQUAL_INT(i, fake_tls.waits);
	}

	fake_tls = (struct fake_tls){.receive_error = ECONNRESET};
	assert_failed(download_https(), "The answer of the server is not complete, or not valid");
}

/* Then only the end of the connection tells that the file is complete, but anybody in the network can close it */
static void test_https_unknown_length(void)
{
	fake_tls = (struct fake_tls){0};
	fake_answer.parts = (const char *const[]){"abc", "def", NULL};
	fake_answer.no_length = true;
	assert_failed(download_https(), "does not tell the length");

	/* With http, everything could be changed anyway */

	TEST_ASSERT_EQUAL_INT(0, download());
	assert_content("abcdef");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* Each part of the file has its length */

	fake_answer.no_length = false;
	fake_answer.chunked = true;
	fake_answer.parts = (const char *const[]){"3\r\nabc\r\n", "3\r\ndef\r\n0\r\n\r\n", NULL};
	TEST_ASSERT_EQUAL_INT(0, download_https());
	assert_content("abcdef");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* As without TLS, it does not wait for a chunk that is already there */

	fake_tls = (struct fake_tls){0};
	fake_answer.parts = (const char *const[]){"3\r\nabc\r\n3\r\ndef\r\n0\r\n\r\n", NULL};
	TEST_ASSERT_EQUAL_INT(0, download_https());
	TEST_ASSERT_EQUAL_INT(1, fake_tls.waits);
	assert_content("abcdef");
}

/* The certificate and the name are verified again for each server */
static void test_https_redirection(void)
{
	char location[64];

	fake_tls = (struct fake_tls){0};
	snprintf(location, sizeof(location), "https://localhost:%d/other", port);

	redirect_to(location);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download(), captured_stderr);
	TEST_ASSERT_EQUAL_INT(1, fake_tls.handshakes);
	TEST_ASSERT_EQUAL_INT(1, fake_tls.discarded);
	TEST_ASSERT_EQUAL_STRING("localhost", fake_tls.hostname);
	TEST_ASSERT_EQUAL_INT(TLS_PEER_VERIFY_REQUIRED, fake_tls.verify);

	redirect_to(location);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_https(), captured_stderr);
	TEST_ASSERT_EQUAL_INT(3, fake_tls.handshakes);
	TEST_ASSERT_EQUAL_STRING("localhost", fake_tls.hostname);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	fake_tls.problems = MBEDTLS_X509_BADCERT_CN_MISMATCH;
	redirect_to(location);
	assert_failed(download(), "is not for 'localhost'");
	TEST_ASSERT_EQUAL_INT(1, fake_requests);
	fake_tls.problems = 0;

	/* Without encryption, anybody in the network could change the image */

	snprintf(location, sizeof(location), "http://127.0.0.1:%d/other", port);
	redirect_to(location);
	assert_failed(download_https(), "from https to http, which is not allowed");
	TEST_ASSERT_EQUAL_INT(1, fake_requests);

	/* Also if it was http in the beginning */

	struct fake_answer second;
	char headers[128];

	snprintf(headers, sizeof(headers), "Location:%s\n", location);
	second = (struct fake_answer){.status = 302, .headers = headers, .parts = image.parts, .next = &image};
	snprintf(location, sizeof(location), "https://127.0.0.1:%d/other", port);
	redirect_to(location);
	fake_answer.next = &second;
	assert_failed(download(), "from https to http, which is not allowed");
	TEST_ASSERT_EQUAL_INT(2, fake_requests);
}

/* As without TLS: no limit for the whole download, and one for each time that it waits for the server */
static void test_https_no_limit_for_the_whole_download(void)
{
	fake_answer.parts = (const char *const[]){"abc", "def", "ghi", NULL};

	fake_tls = (struct fake_tls){0};
	TEST_ASSERT_EQUAL_INT(0, download_https());
	TEST_ASSERT_EQUAL_INT(60000, fake_timeout);
	TEST_ASSERT_TRUE(fake_tls.has_send_timeout);
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* recv() has the limit, and fails when it is over */

	fake_tls = (struct fake_tls){.receive_error = EAGAIN};
	assert_failed(download_https(), "The server is too slow, or does not answer");
	TEST_ASSERT_EQUAL_INT(1, fake_tls.waits);
}

static void test_https_connection_fails(void)
{
	fake_tls = (struct fake_tls){.error = ECONNABORTED};
	assert_failed(download_https(), "The TLS handshake with '127.0.0.1' failed. The server may");
	fake_tls = (struct fake_tls){.error = ETIMEDOUT};
	assert_failed(download_https(), "The server is too slow, or does not answer");
	fake_tls = (struct fake_tls){.error = ECONNREFUSED};
	assert_failed(download_https(), "Failed to connect to '127.0.0.1': Connection refused\n");
	TEST_ASSERT_EQUAL_STRING("", fake_request);
}

struct fake_proxy {
	const char *answer;
	char request[256];
};

/* Read a complete request, and answer it */
static void *run_proxy(void *arg)
{
	size_t len = 0;
	struct fake_proxy *proxy = arg;
	const int s = accept(listener, NULL, NULL);

	memset(proxy->request, 0, sizeof(proxy->request));

	while (!strstr(proxy->request, "\r\n\r\n")) {
		const ssize_t n = read(s, proxy->request + len, sizeof(proxy->request) - 1 - len);

		if (n <= 0) {
			break;
		}

		len += n;
	}

	if (write(s, proxy->answer, strlen(proxy->answer)) < 0) {
		abort();
	}

	close(s);

	return NULL;
}

static int download_with_proxy(struct fake_proxy *proxy)
{
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&server_thread, NULL, run_proxy, proxy));
	has_server_thread = true;

	return download_url("https://[::2]:444/a");
}

/* The proxy only connects us to the server, and then TLS begins in the same connection */
static void test_https_proxy(void)
{
	struct fake_proxy proxy = {.answer = "HTTP/1.1 200 OK\r\nX: y\r\n\r\n"};

	fake_tls = (struct fake_tls){0};
	fake_answer.parts = (const char *const[]){"abc", NULL};
	set_proxy("me:secret@");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, download_with_proxy(&proxy), captured_stderr);
	TEST_ASSERT_EQUAL_STRING("CONNECT [::2]:444 HTTP/1.1\r\nHost: [::2]:444\r\n"
				 "Proxy-Authorization: Basic bWU6c2VjcmV0\r\n\r\n",
				 proxy.request);
	TEST_ASSERT_EQUAL_INT(1, fake_tls.tunnels);
	TEST_ASSERT_EQUAL_INT(1, fake_tls.handshakes);
	TEST_ASSERT_EQUAL_INT(TLS_PEER_VERIFY_REQUIRED, fake_tls.verify);
	TEST_ASSERT_EQUAL_STRING("::2", fake_tls.hostname);

	/* The server must not get the password */

	TEST_ASSERT_EQUAL_STRING("[::2] /a", fake_request);
	TEST_ASSERT_EQUAL_STRING("", fake_header);
	assert_content("abc");
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("a")));

	/* The next download without a proxy is not in the tunnel */

	TEST_ASSERT_EQUAL_INT(0, setenv("no_proxy", "127.0.0.1", 1));
	TEST_ASSERT_EQUAL_INT(0, download_https());
	TEST_ASSERT_EQUAL_INT(1, fake_tls.tunnels);
}

static void test_https_proxy_fails(void)
{
	static const struct {
		const char *answer;
		const char *message;
	} cases[] = {
		{"HTTP/1.1 407 No\r\n\r\n", "The proxy needs another user or password"},
		{"HTTP/1.0 503 No\r\nX: y\r\n\r\n", "The proxy does not connect to '[::2]'"},
		{"HTTP/1.1 200 OK\r\nX: y\r\n", "The answer of the server is not complete"},
		{"", "The answer of the server is not complete"},
		{"SSH-2.0-x\r\n\r\n", "The answer of the server is not complete"},
	};

	set_proxy("");

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct fake_proxy proxy = {.answer = cases[i].answer};

		fake_tls = (struct fake_tls){0};
		fake_request[0] = '\0';
		assert_failed(download_with_proxy(&proxy), cases[i].message);
		TEST_ASSERT_EQUAL_INT(0, fake_tls.tunnels);
		TEST_ASSERT_EQUAL_STRING("", fake_request);
	}

	/* It sends a byte from time to time, so no wait is too long. But it must not keep the thread forever. */

	struct fake_proxy slow = {.answer = "HTTP/1.1 200 OK\r\n\r\n"};

	fake_waits = 0;
	fake_delay = 30;
	assert_failed(download_with_proxy(&slow), "The server is too slow, or does not answer");
	TEST_ASSERT_LESS_THAN_INT((int)strlen(slow.answer), fake_waits);
	fake_delay = 0;

	/* The certificate is as important as without a proxy */

	struct fake_proxy proxy = {.answer = "HTTP/1.1 200 OK\r\n\r\n"};

	fake_tls = (struct fake_tls){.problems = MBEDTLS_X509_BADCERT_NOT_TRUSTED};
	assert_failed(download_with_proxy(&proxy), "The certificate of '::2' is not trusted");
	TEST_ASSERT_EQUAL_INT(1, fake_tls.tunnels);
	TEST_ASSERT_EQUAL_STRING("", fake_request);
}
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_status);
	RUN_TEST(test_part_of_a_file);
	RUN_TEST(test_long_headers);
	RUN_TEST(test_kept_redirection);
	RUN_TEST(test_status_without_memory);
	RUN_TEST(test_one_part);
	RUN_TEST(test_two_at_once);
	RUN_TEST(test_several_parts);
	RUN_TEST(test_not_found);
	RUN_TEST(test_other_status);
	RUN_TEST(test_connection_lost);
	RUN_TEST(test_no_space);
	RUN_TEST(test_no_server);
	RUN_TEST(test_no_place_for_a_connection);
	RUN_TEST(test_no_limit_for_the_whole_download);
	RUN_TEST(test_request_is_not_read);
	RUN_TEST(test_too_slow);
	RUN_TEST(test_chunks);
	RUN_TEST(test_host_header);
	RUN_TEST(test_url_parts);
	RUN_TEST(test_addresses);
	RUN_TEST(test_invalid_urls);
	RUN_TEST(test_schema_in_capital_letters);
	RUN_TEST(test_redirection);
	RUN_TEST(test_redirection_relative);
	RUN_TEST(test_redirection_headers);
	RUN_TEST(test_redirection_long);
	RUN_TEST(test_redirection_refused);
	RUN_TEST(test_redirection_limit);
	RUN_TEST(test_redirection_without_memory);
	RUN_TEST(test_proxy);
	RUN_TEST(test_proxy_fails);
#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
	RUN_TEST(test_https);
	RUN_TEST(test_https_certificates_of_the_application);
	RUN_TEST(test_https_special_certificates);
	RUN_TEST(test_https_certificate_not_accepted);
	RUN_TEST(test_https_connection_lost);
	RUN_TEST(test_https_unknown_length);
	RUN_TEST(test_https_redirection);
	RUN_TEST(test_https_no_limit_for_the_whole_download);
	RUN_TEST(test_https_connection_fails);
	RUN_TEST(test_https_proxy);
	RUN_TEST(test_https_proxy_fails);
#endif
	return UNITY_END();
}
