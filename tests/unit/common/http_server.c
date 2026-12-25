/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "http_server.h"

static int listener;
static int port;
static pthread_t thread;
static const char *body;
static size_t body_size;
static char last_request[1024];

static void check(bool condition, const char *what)
{
	if (!condition) {
		perror(what);
		abort();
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

static bool starts_with(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}

static void serve(int s)
{
	static char request[8192]; /* Only used by one thread, and too large for the stack of a small device */
	size_t len = 0;

	do {
		ssize_t n = recv(s, request + len, sizeof(request) - 1 - len, 0);
		if (n <= 0) {
			return;
		}

		len += n;
		request[len] = '\0';
	} while (!strstr(request, "\r\n\r\n"));

	snprintf(last_request, sizeof(last_request), "%.*s", (int)strcspn(request, "\r"), request);

	if (starts_with(request, "GET /file")) {
		respond(s, "200 OK", "", body_size, body_size);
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

static void *server_thread(void *arg)
{
	(void)arg;

	/* Stopped by shutdown() */

	for (int s; (s = accept4(listener, NULL, NULL, SOCK_CLOEXEC)) >= 0;) {
		serve(s);
		close(s);
	}

	return NULL;
}

int http_server_start(const void *data, size_t size)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t len = sizeof(address);

	body = data;
	body_size = size;
	last_request[0] = '\0';

	/* Do not use a proxy to connect to ourselves */

	setenv("no_proxy", "127.0.0.1", 1);

	listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	check(listener >= 0, "socket");
	check(!bind(listener, (struct sockaddr *)&address, sizeof(address)), "bind");
	check(!listen(listener, 8), "listen");
	check(!getsockname(listener, (struct sockaddr *)&address, &len), "getsockname");
	port = ntohs(address.sin_port);
	check(!pthread_create(&thread, NULL, server_thread, NULL), "pthread_create");

	return port;
}

void http_server_stop(void)
{
	shutdown(listener, SHUT_RDWR);
	pthread_join(thread, NULL);
	close(listener);
}

const char *http_server_last_request(void)
{
	return last_request;
}
