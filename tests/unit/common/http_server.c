/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/memory.h>

#include "http_server.h"

/* Zephyr does not have these, because it has no other programs and no signals */

#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define REQUEST_SIZE 8192

static int listener;
static bool running;
static bool stopping;
static int last_connection;
static int port;
static pthread_t thread;
static const char *body;
static size_t body_size;
static char last_request[1024];
static char *(*request_handler)(void *arg, const char *request, size_t *size);
static void *handler_arg;

/* This only ends the test, and not all the other ones of a board */
static void check(bool condition, const char *what)
{
	if (!condition) {
		const int error = errno;

		if (listener >= 0) {
			close(listener);
			listener = -1;
		}

		errno = error;
		perror(what);
		TEST_FAIL_MESSAGE(what);
	}
}

static void send_all(int s, const char *data, size_t size)
{
	while (size) {
		ssize_t n = send(s, data, size, MSG_NOSIGNAL);
		if (n <= 0) {
			return;
		}

		data += n;
		size -= n;
	}
}

static void respond(int s, const char *status, const char *header, size_t size, size_t content_length)
{
	char head[512];

	int len = snprintf(head, sizeof(head), "HTTP/1.1 %s\r\n%sContent-Length: %zu\r\nConnection: close\r\n\r\n",
			   status, header, content_length);

	send_all(s, head, len);
	send_all(s, body, size);
}

static void respond_with_file(int s, const char *request)
{
	char head[256];
	size_t start = 0;
	const char *range = strstr(request, "\r\nRange: bytes=");

	if (!range || sscanf(range, "\r\nRange: bytes=%zu-", &start) != 1 || start >= body_size) {
		respond(s, "200 OK", "", body_size, body_size);
		return;
	}

	const int len = snprintf(head, sizeof(head),
				 "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %zu-%zu/%zu\r\n"
				 "Content-Length: %zu\r\nConnection: close\r\n\r\n",
				 start, body_size - 1, body_size, body_size - start);

	send_all(s, head, len);
	send_all(s, body + start, body_size - start);
}

static bool starts_with(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}

static void answer_request(int s, char *request)
{
	size_t len = 0;

	do {
		ssize_t n = recv(s, request + len, REQUEST_SIZE - 1 - len, 0);
		if (n <= 0) {
			return;
		}

		len += n;
		request[len] = '\0';
	} while (!strstr(request, "\r\n\r\n"));

	snprintf(last_request, sizeof(last_request), "%.*s", (int)strcspn(request, "\r"), request);

	if (request_handler) {
		size_t size = 0;
		char *response = request_handler(handler_arg, request, &size);

		if (response) {
			send_all(s, response, size);
		}

		ocre_platform_free(response);
	} else if (starts_with(request, "GET /file")) {
		respond_with_file(s, request);
	} else if (starts_with(request, "GET /private ")) {
		if (strstr(request, "\r\nAuthorization: Bearer abc\r\n")) {
			respond(s, "200 OK", "", body_size, body_size);
		} else {
			respond(s, "401 Unauthorized", "WWW-Authenticate: Bearer realm=\"x\"\r\n", 5, 5);
		}
	} else if (starts_with(request, "GET /redirect-private ")) {
		respond(s, "307 Temporary Redirect", "Location: private\r\n", 5, 5);
	} else if (starts_with(request, "GET /redirect ")) {
		respond(s, "302 Found", "Location: /file\r\n", 0, 0);
	} else if (starts_with(request, "GET /redirect-absolute ")) {
		char header[64];
		snprintf(header, sizeof(header), "Location: http://127.0.0.1:%d/file\r\n", port);
		respond(s, "302 Found", header, 0, 0);
	} else if (starts_with(request, "GET /redirect-local ")) {
		respond(s, "302 Found", "Location: file:///etc/passwd\r\n", 0, 0);
	} else if (starts_with(request, "GET /redirect-nowhere ")) {
		respond(s, "302 Found", "", body_size, body_size);
	} else if (starts_with(request, "GET /incomplete ")) {
		respond(s, "200 OK", "", body_size / 2, body_size);
	} else if (starts_with(request, "GET /stall ")) {
		respond(s, "200 OK", "", body_size / 2, body_size);
		recv(s, request, 1, 0);
	} else {
		respond(s, "404 Not Found", "", body_size, body_size);
	}
}

static void serve(int s)
{
	char *request = ocre_platform_malloc(REQUEST_SIZE);

	if (request) {
		answer_request(s, request);
	}

	ocre_platform_free(request);
}

static void *server_thread(void *arg)
{
	(void)arg;

	for (int s; (s = accept(listener, NULL, NULL)) >= 0;) {
		if (__atomic_load_n(&stopping, __ATOMIC_SEQ_CST)) {
			/* If the connection was closed here, connect() of this client could fail */

			last_connection = s;
			break;
		}

		serve(s);
		close(s);
	}

	return NULL;
}

int http_server_start(const void *data, size_t size)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(0x7f000001)};
	socklen_t len = sizeof(address);

	body = data;
	body_size = size;
	last_request[0] = '\0';

	stopping = false;

	/* Do not use a proxy to connect to ourselves */

	setenv("no_proxy", "127.0.0.1", 1);

	listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	check(listener >= 0, "socket");
	check(!bind(listener, (struct sockaddr *)&address, sizeof(address)), "bind");
	check(!listen(listener, 8), "listen");
	check(!getsockname(listener, (struct sockaddr *)&address, &len), "getsockname");
	port = ntohs(address.sin_port);
	check(!pthread_create(&thread, NULL, server_thread, NULL), "pthread_create");
	running = true;

	return port;
}

/* A device only has a few connections, and the ones before this stay in use for a moment after they were closed */
static int connect_last_client(void)
{
	const struct sockaddr_in address = {
		.sin_family = AF_INET,
		.sin_port = htons(port),
		.sin_addr.s_addr = htonl(0x7f000001),
	};

	for (int i = 0; i < 100; i++) {
		const int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

		if (s >= 0 && !connect(s, (const struct sockaddr *)&address, sizeof(address))) {
			return s;
		}

		if (s >= 0) {
			close(s);
		}

		usleep(50000);
	}

	return -1;
}

void http_server_stop(void)
{
	if (!running) {
		return;
	}

	/* Not every system ends accept() after a shutdown(), so this is the last client */

	__atomic_store_n(&stopping, true, __ATOMIC_SEQ_CST);

	const int last = connect_last_client();

	/* The server still runs, and needs its socket. So the next call can try again. After a test that failed or was
	 * ignored, each assertion ends the cleanup, even if it is fulfilled.
	 */

	if (last < 0) {
		TEST_FAIL_MESSAGE("connect");
	}

	running = false;
	pthread_join(thread, NULL);
	close(last);
	close(last_connection);
	close(listener);
	request_handler = NULL;
}

void http_server_set_handler(char *(*handler)(void *arg, const char *request, size_t *size), void *arg)
{
	/* The thread of the server only reads it after a client has connected */

	handler_arg = arg;
	request_handler = handler;
}

const char *http_server_last_request(void)
{
	return last_request;
}
