/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/protocol.h>
#include <ocre/platform/local.h>
#include <ocre/platform/tls.h>

#include "make_pipe.h"
#include "../../../src/programs/common/bridge.h"
#include "../common/fail_alloc.h"

/* How much the other end can send at the start, as it is in the messages */
#define TEXT_OF(number)	    #number
#define TEXT_OF_VALUE(name) TEXT_OF(name)
#define WINDOW_TEXT	    TEXT_OF_VALUE(OCRE_IPC_STREAM_WINDOW)

/* The boards only have it if their firmware enables it */
#if !defined(OCRE_TEST_BOARD_DIRECTORY) || defined(CONFIG_NET_IPv6) || defined(CONFIG_NET_IPV6)
#define HAS_IPV6
#endif

/* The size of an answer */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define LARGE 20000
#else
#define LARGE 300000
#endif

/* The test is the client, the server, and the clock */
static struct ocre_bridge *bridge;
static int client;
static int server;
static int64_t now;

/* How long each ocre_bridge_handle() takes */
static int64_t handling_time;

/* What the server has received */
static struct ocre_ipc_message request;
static int files[OCRE_IPC_STDIO_COUNT];
static size_t file_count;

static bool fail_connect;
static int pipes_before_failure;
static bool terminals[OCRE_IPC_STDIO_COUNT];
static int pipe_count;

/* The address of the client, or NULL for the one that it really has. "?" is a kind that nobody knows. */
static const char *peer;

int __real_getpeername(int s, struct sockaddr *address, socklen_t *len);

int __wrap_getpeername(int s, struct sockaddr *address, socklen_t *len)
{
	struct sockaddr_storage storage = {.ss_family = 99};

	if (!peer) {
		return __real_getpeername(s, address, len);
	}

	if (inet_pton(AF_INET, peer, &((struct sockaddr_in *)&storage)->sin_addr) == 1) {
		storage.ss_family = AF_INET;
	} else if (inet_pton(AF_INET6, peer, &((struct sockaddr_in6 *)&storage)->sin6_addr) == 1) {
		storage.ss_family = AF_INET6;
	}

	memcpy(address, &storage, sizeof(storage));
	*len = sizeof(storage);

	return 0;
}

static void close_fd(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

static void send_to(int fd, const char *text)
{
	/* On Zephyr, one call does not always write all of it */

	for (size_t len = strlen(text); len;) {
		const ssize_t n = write(fd, text, len);

		TEST_ASSERT_GREATER_THAN_INT(0, n);
		text += n;
		len -= n;
	}
}

/* What the server answers before it gets a request. NULL if it waits for one. */
static const char *busy_answer;

static int connect_server(void *arg)
{
	int ends[2];

	TEST_ASSERT_EQUAL_PTR(&bridge, arg);

	if (fail_connect) {
		return -1;
	}

	fail_alloc_pause(true);
	make_connection(ends);
	fail_alloc_pause(false);
	server = ends[0];

	if (busy_answer) {
		/* It does not read the request */

		send_to(server, busy_answer);
		close_fd(&server);
	}

	return ends[1];
}

static int open_pipe(void *arg, int ends[2], bool terminal)
{
	(void)arg;

	if (!pipes_before_failure) {
		return -1;
	}

	pipes_before_failure--;
	terminals[pipe_count++] = terminal;

#ifdef OCRE_TEST_BOARD_DIRECTORY
	return ocre_platform_local_pipe(ends, 256); /* As in remote.c */
#else
	return pipe2(ends, O_CLOEXEC);
#endif
}

static bool has_key;

static bool is_allowed(void *arg)
{
	TEST_ASSERT_EQUAL_PTR(&bridge, arg);

	return has_key;
}

static struct ocre_bridge_ops ops = {.connect = connect_server, .open_pipe = open_pipe, .arg = &bridge};

void setUp(void)
{
	ignore_sigpipe();
	bridge = NULL;
	client = -1;
	server = -1;
	now = 1000000;
	handling_time = 0;
	fail_connect = false;
	busy_answer = NULL;
	pipes_before_failure = OCRE_IPC_STDIO_COUNT;
	pipe_count = 0;
	file_count = 0;
	ops.keeps_server = false;
	ops.is_allowed = NULL;
	memset(files, -1, sizeof(files));
}

void tearDown(void)
{
	fail_alloc_stop();

	if (bridge) {
		ocre_bridge_destroy(bridge);
	}

	ocre_ipc_clear(&request);
	close_fd(&client);
	close_fd(&server);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_fd(&files[i]);
	}
}

static void connect_client(const struct ocre_ipc_message *received)
{
	int ends[2];

	make_connection(ends);
	client = ends[0];
	bridge = ocre_bridge_create(&ops, ends[1], NULL, received, now);
	TEST_ASSERT_NOT_NULL(bridge);
}

/* Do everything that is possible at this time. Returns false when the bridge has finished. */
static bool run(void)
{
	for (int i = 0; i < 1000; i++) {
		struct pollfd pfds[OCRE_BRIDGE_PFDS];
		const int64_t deadline = ocre_bridge_get_events(bridge, pfds, now);

		if (!poll(pfds, OCRE_BRIDGE_PFDS, 0) && deadline > now) {
			return true;
		}

		if (!ocre_bridge_handle(bridge, pfds, now)) {
			ocre_bridge_destroy(bridge);
			bridge = NULL;
			return false;
		}

		now += handling_time;
	}

	TEST_FAIL_MESSAGE("The bridge is never ready. It would use all the time of the processor.");

	return false;
}

static void assert_received(int fd, const char *expected)
{
	ssize_t n = 0;
	size_t len = 0;
	char text[1024];
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	/* One call does not always read all of it */

	do {
		len += n;
		n = poll(&pfd, 1, 0) > 0 ? read(fd, text + len, sizeof(text) - 1 - len) : 0;
	} while (n > 0);

	text[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, text);
}

static void assert_closed(int fd)
{
	char byte;
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, 0), "It is still open");
	TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(0, read(fd, &byte, 1), "There is something to read");
}

/* The bridge has closed its end, and the client still has some time to read everything and to close the connection */
static void assert_half_closed(int fd)
{
#ifdef __ZEPHYR__
	/* There, shutdown() does not end a connection, so the client sees the end when its time is over */

	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	TEST_ASSERT_EQUAL_INT(0, poll(&pfd, 1, 0));
#else
	assert_closed(fd);
#endif
}

/* What the server gets from any local client */
static void receive_request(const char *expected)
{
	char data[4096];
	ssize_t n = ocre_platform_local_receive(server, data, sizeof(data) - 1, files, &file_count);

	TEST_ASSERT_GREATER_THAN_INT(0, n);
	data[n] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, data);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_decode(data, n, false, &request));
}

/* The client has the answer, and has no limit for how long it waits before the next request */
static void assert_next_request(void)
{
	assert_received(client, "");
	TEST_ASSERT_EQUAL_INT64(now, ocre_bridge_get_idle_since(bridge));
	now += 1000000000;
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT64(now - 1000000000, ocre_bridge_get_idle_since(bridge));
	close_fd(&server);
	fail_connect = false;
	file_count = 0;
	ocre_ipc_clear(&request);
	send_to(client, "ocre 1 pause\nid=next\n\n");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT64(INT64_MAX, ocre_bridge_get_idle_since(bridge));
	receive_request("ocre 1 pause\nid=next\n\n");
	TEST_ASSERT_EQUAL_INT(0, file_count);
	send_to(server, "ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 ok\n\n");
	assert_closed(server);
}

/* The client has the last answer. If it does not close the connection, the bridge does it after a moment. */
static void assert_finished(void)
{
	assert_received(client, "");
	now += 500;
	TEST_ASSERT_TRUE(run());
	assert_half_closed(client);
}

/* The server ends its work as for any client: it closes its files, and then answers */
static void answer(const char *text)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_fd(&files[i]);
	}

	send_to(server, text);
	close_fd(&server);
}

/* All the places for commands can be taken. The client has to know this reason. */
static void test_server_is_busy(void)
{
	static const char *const requests[] = {"ocre 1 containers\n\n",
					       "ocre 1 logs\nid=a\nstreams=inside\n\nmore 1 100\nmore 2 100\n"};

	for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
		pipes_before_failure = OCRE_IPC_STDIO_COUNT;
		busy_answer = "ocre 1 error busy\nmessage=Too many commands are running\n\n";
		connect_client(NULL);
		send_to(client, requests[i]);
		TEST_ASSERT_TRUE(run());

		/* With streams, their end comes first */

		char text[400] = {0};
		ssize_t len = read(client, text, sizeof(text) - 1);

		TEST_ASSERT_GREATER_THAN_INT(0, len);

		if (i) {
			send_to(client, "end 1\nend 2\n");
			TEST_ASSERT_TRUE(run());
			fcntl(client, F_SETFL, O_NONBLOCK);
			len += read(client, text + len, sizeof(text) - 1 - len);
		}

		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, busy_answer), text);
		close_fd(&client);
		TEST_ASSERT_FALSE(run());
	}
}

static void test_without_streams(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 contai");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT(-1, server);
	send_to(client, "ners\nid=a\\\\b\\n\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 containers\nid=a\\\\b\\n\n\n");
	TEST_ASSERT_EQUAL_INT(0, file_count);
	assert_received(client, "");

	/* The answer can come in parts, and be long */

	char *large = malloc(LARGE);

	TEST_ASSERT_NOT_NULL(large);
	memset(large, 'x', LARGE);
	send_to(server, "ocre 1 ok\nid=");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 ok\nid=");
	TEST_ASSERT_EQUAL_INT(0, fcntl(server, F_SETFL, O_NONBLOCK));

	size_t written = 0;
	size_t received = 0;

	while (received < LARGE) {
		char data[5000];
		ssize_t n = written < LARGE ? write(server, large + written, LARGE - written) : 0;

		written += n > 0 ? n : 0;
		TEST_ASSERT_TRUE(run());
		n = recv(client, data, sizeof(data), MSG_DONTWAIT);
		TEST_ASSERT_GREATER_THAN_INT(0, n);
		TEST_ASSERT_EACH_EQUAL_CHAR('x', data, n);
		received += n;
	}

	free(large);
	send_to(server, "\n\n");
	close_fd(&server);
	TEST_ASSERT_TRUE(run());
	assert_received(client, "\n\n");

	/* The client has to close the connection first, so that the client has to remember it, and not the device */

	assert_received(client, "");
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
}

static void test_streams(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 start\nterminal_stderr=1\nid=web\nstreams=inside\nkeep=1\n\n");
	TEST_ASSERT_TRUE(run());

	/* The server does not know that there are streams */

	receive_request("ocre 1 start\nid=web\nkeep=1\n\n");
	TEST_ASSERT_EQUAL_INT(OCRE_IPC_STDIO_COUNT, file_count);
	TEST_ASSERT_FALSE(terminals[0]);
	TEST_ASSERT_FALSE(terminals[1]);
	TEST_ASSERT_TRUE(terminals[2]);
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");

	send_to(client, "more 1 5\nmore 2 100\ndata 0 5\ninput");
	TEST_ASSERT_TRUE(run());
	assert_received(files[0], "input");
	send_to(files[2], "err");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 2 3\nerr");

	/* The last output has to come before the answer, also if the client does not want all of it yet */

	send_to(files[1], "last output");
	answer("ocre 1 ok\nexit_code=3\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "end 0\ndata 1 5\nlast end 2\n");
	now += 1000000;
	TEST_ASSERT_TRUE(run());
	assert_received(client, "");
	send_to(client, "more 1 100\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 6\noutputend 1\nocre 1 ok\nexit_code=3\n\n");
	assert_next_request();
}

/* The client did not know yet that the container has ended, and has sent more. This is not for the next container. */
static void test_input_after_the_end(void)
{
	for (int i = 0; i < 3; i++) {
		pipes_before_failure = OCRE_IPC_STDIO_COUNT;
		pipe_count = 0;
		file_count = 0;

		if (!i) {
			connect_client(NULL);
		}

		send_to(client, "ocre 1 start\nid=web\nstreams=inside\n\n");
		TEST_ASSERT_TRUE(run());
		ocre_ipc_clear(&request);
		receive_request("ocre 1 start\nid=web\n\n");
		assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");
		send_to(client, "more 1 100\nmore 2 100\ndata 0 9\ninput");
		TEST_ASSERT_TRUE(run());
		assert_received(files[0], "input");
		answer("ocre 1 ok\nexit_code=0\n\n");
		TEST_ASSERT_TRUE(run());
		assert_received(client, "end 0\nend 1\nend 2\nocre 1 ok\nexit_code=0\n\n");

		/* It cannot stop in the middle of a block. After that, there is no limit. */

		TEST_ASSERT_EQUAL_INT64(INT64_MAX, ocre_bridge_get_idle_since(bridge));
		send_to(client, "moredata 0 4\nlostend 0\n");
		TEST_ASSERT_TRUE(run());
		TEST_ASSERT_EQUAL_INT64(now, ocre_bridge_get_idle_since(bridge));
		now += 1000000;
		TEST_ASSERT_TRUE(run());
	}

	/* The next request does not come completely */

	send_to(client, "ocre 1 star");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT64(INT64_MAX, ocre_bridge_get_idle_since(bridge));
	now += 9999;
	TEST_ASSERT_TRUE(run());
	now++;
	TEST_ASSERT_FALSE(run());
	assert_closed(client);
}

/* It does not wait for the end of the answer. This is not allowed, but it must not wait forever. */
static void test_next_request_too_early(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 volumes\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 volumes\n\n");
	send_to(server, "ocre 1 ok\n");
	TEST_ASSERT_TRUE(run());
	send_to(client, "ocre 1 info\n\n");
	TEST_ASSERT_TRUE(run());
	send_to(server, "\n");

	const int first = server;

	TEST_ASSERT_TRUE(run());
	close(first);
	ocre_ipc_clear(&request);
	receive_request("ocre 1 info\n\n");
	assert_received(client, "ocre 1 ok\n\n");
}

/* Somebody else needs the place, or the server ends */
static void test_end(void)
{
	static const char closing[] = "ocre 1 error closing\n\n";

	/* Between two requests, the client knows it at once. It has some time to read this. */

	connect_client(NULL);
	send_to(client, "ocre 1 info\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 info\n\n");
	answer("ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(ocre_bridge_end(bridge, now));
	TEST_ASSERT_EQUAL_INT64(INT64_MAX, ocre_bridge_get_idle_since(bridge));

	/* This request is not read, so the client can send it again */

	send_to(client, "ocre 1 kill\nid=a\n\n");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT(-1, server);
	assert_received(client, closing);
	assert_half_closed(client);
	now += 299;
	TEST_ASSERT_TRUE(run());
	now++;
	TEST_ASSERT_FALSE(run());
	assert_closed(client);
	tearDown();
	setUp();

	/* With a request, it first gets the answer */

	connect_client(NULL);
	send_to(client, "ocre 1 start\nid=web\nstreams=inside\n\nmore 1 9\nmore 2 9\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 start\nid=web\n\n");
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");
	TEST_ASSERT_TRUE(ocre_bridge_end(bridge, now));
	TEST_ASSERT_TRUE(run());
	assert_received(client, "");
	send_to(files[1], "out");
	answer("ocre 1 ok\nexit_code=0\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 3\noutend 0\nend 2\nend 1\nocre 1 ok\nexit_code=0\n\n"
				"ocre 1 error closing\n\n");
	assert_half_closed(client);
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
	tearDown();
	setUp();

	/* The client is in the middle of something: of the next request, or of input that nobody reads anymore. Then
	 * the next request comes too late.
	 */

	for (int i = 0; i < 2; i++) {
		pipes_before_failure = OCRE_IPC_STDIO_COUNT;
		connect_client(NULL);
		send_to(client, i ? "ocre 1 start\nid=web\nstreams=inside\n\nmore 1 9\nmore 2 9\n" : "ocre 1 info\n\n");
		TEST_ASSERT_TRUE(run());
		receive_request(i ? "ocre 1 start\nid=web\n\n" : "ocre 1 info\n\n");
		assert_received(client, i ? "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n" : "");

		if (i) {
			send_to(client, "data 0 5\nab");
			TEST_ASSERT_TRUE(run());
		}

		answer("ocre 1 ok\n\n");
		TEST_ASSERT_TRUE(run());
		assert_received(client, i ? "end 0\nend 1\nend 2\nocre 1 ok\n\n" : "ocre 1 ok\n\n");

		if (!i) {
			send_to(client, "ocre 1 ki");
			TEST_ASSERT_TRUE(run());
		}

		TEST_ASSERT_TRUE(ocre_bridge_end(bridge, now));
		TEST_ASSERT_TRUE(run());
		assert_received(client, "");
		send_to(client, i ? "cdeocre 1 kill\nid=a\n\n" : "ll\nid=a\n\n");
		TEST_ASSERT_TRUE(run());
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, server, "The server got the request");
		assert_received(client, closing);
		assert_half_closed(client);
		tearDown();
		setUp();
	}

	/* There was no request yet */

	connect_client(NULL);
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT64(INT64_MAX, ocre_bridge_get_idle_since(bridge));
	TEST_ASSERT_FALSE(ocre_bridge_end(bridge, now));
}

/* The user removes the key of a client that is connected */
static void test_removed_key(void)
{
	ops.is_allowed = is_allowed;
	has_key = true;
	connect_client(NULL);

	for (int i = 0; i < 2; i++) {
		send_to(client, "ocre 1 pause\nid=a\n\n");
		TEST_ASSERT_TRUE(run());
		ocre_ipc_clear(&request);
		receive_request("ocre 1 pause\nid=a\n\n");
		has_key = i == 0;

		/* It still gets the answer to what the server does already */

		answer("ocre 1 ok\n\n");
		TEST_ASSERT_TRUE(run());
		assert_received(client, "ocre 1 ok\n\n");
	}

	send_to(client, "ocre 1 kill\nid=a\n\n");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT(-1, server);
	assert_received(client, "ocre 1 error closing\n\n");
	assert_half_closed(client);
}

/* On Linux, the server also keeps its connection to the bridge */
static void test_server_keeps_connection(void)
{
	ops.keeps_server = true;
	connect_client(NULL);

	for (int i = 0; i < 3; i++) {
		pipes_before_failure = OCRE_IPC_STDIO_COUNT;
		pipe_count = 0;
		file_count = 0;
		ocre_ipc_clear(&request);

		/* A new one would fail */

		fail_connect = i > 0;
		send_to(client,
			i % 2 ? "ocre 1 info\n\n" : "ocre 1 logs\nid=a\nstreams=inside\n\nmore 1 9\nmore 2 9\n");
		TEST_ASSERT_TRUE(run());
		receive_request(i % 2 ? "ocre 1 info\n\n" : "ocre 1 logs\nid=a\n\n");
		assert_received(client, i % 2 ? "" : "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");

		for (int j = 0; j < OCRE_IPC_STDIO_COUNT; j++) {
			close_fd(&files[j]);
		}

		send_to(server, "ocre 1 ok\n\n");
		TEST_ASSERT_TRUE(run());
		assert_received(client, i % 2 ? "ocre 1 ok\n\n" : "end 0\nend 1\nend 2\nocre 1 ok\n\n");
		TEST_ASSERT_EQUAL_INT64(now, ocre_bridge_get_idle_since(bridge));
	}

	/* An answer of the bridge itself does not wait for the server. The connection stays, because the server knows
	 * it. */

	pipes_before_failure = 0;
	send_to(client, "ocre 1 logs\nid=a\nstreams=inside\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 error failed\nmessage=Failed to create a pipe\n\n");

	/* The server ends between two requests */

	close_fd(&server);
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 error closing\n\n");
	assert_half_closed(client);
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
	tearDown();
	setUp();

	/* The client goes */

	ops.keeps_server = true;
	connect_client(NULL);
	send_to(client, "ocre 1 info\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 info\n\n");
	send_to(server, "ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(run());
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
	assert_closed(server);
	tearDown();
	setUp();

	/* If the server did not get any request, it does not know when the client is idle. So the client cannot stay.
	 */

	ops.keeps_server = true;
	pipes_before_failure = 0;
	connect_client(NULL);
	send_to(client, "ocre 1 logs\nid=a\nstreams=inside\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 error failed\nmessage=Failed to create a pipe\n\n"
				"ocre 1 error closing\n\n");
	assert_half_closed(client);
}

/* Many short lines must not need a packet for each one */
static void test_short_output(void)
{
#ifndef __ZEPHYR__
	char block[OCRE_IPC_STREAM_CHUNK];
#endif

	connect_client(NULL);
	send_to(client, "ocre 1 start\nid=web\nstreams=inside\n\nmore 1 10000\nmore 2 100\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 start\nid=web\n\n");
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");

	/* The first one does not wait */

	send_to(files[1], "one\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 4\none\n");

	/* What comes soon after it goes together, also from the other stream */

	send_to(files[1], "two\n");
	TEST_ASSERT_TRUE(run());
	now += 9;
	send_to(files[1], "three\n");
	send_to(files[2], "err\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "");
	now++;
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 10\ntwo\nthree\ndata 2 4\nerr\n");

	/* The input of the container never waits */

	send_to(client, "data 0 2\nin");
	TEST_ASSERT_TRUE(run());
	assert_received(files[0], "in");

	/* After a pause, there is no reason to wait */

	now += 10;
	TEST_ASSERT_TRUE(run());
	send_to(files[1], "four\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 5\nfour\n");

	now += 10;
	TEST_ASSERT_TRUE(run());

#ifndef __ZEPHYR__
	/* A complete block does not start to wait. A pipe of Zephyr is too small for one. */

	memset(block, 'x', sizeof(block));

	for (int i = 0; i < 2; i++) {
		ssize_t n;
		size_t len = 0;
		char received[sizeof(block) + 20];

		TEST_ASSERT_EQUAL_INT(sizeof(block), write(files[1], block, sizeof(block)));

		/* Not every connection can hold all of it at once */

		do {
			TEST_ASSERT_TRUE(run());
			n = recv(client, received, sizeof(received), MSG_DONTWAIT);
			len += n > 0 ? n : 0;
		} while (n > 0);

		TEST_ASSERT_EQUAL_size_t(strlen("data 1 1024\n") + sizeof(block), len);
	}
#endif

	/* The time begins after the send. On a small device, this takes long, and the container cannot run. */

	handling_time = 50;
	send_to(files[1], "slow\n");
	TEST_ASSERT_TRUE(run());
	handling_time = 0;
	assert_received(client, "data 1 5\nslow\n");
	send_to(files[1], "a\n");
	TEST_ASSERT_TRUE(run());
	send_to(files[1], "b\n");
	now += 9;
	TEST_ASSERT_TRUE(run());
	assert_received(client, "");
	now++;
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 4\na\nb\n");
	now += 10;
	TEST_ASSERT_TRUE(run());

	/* The end does not wait either */

	send_to(files[1], "five\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 5\nfive\n");
	send_to(files[1], "six\n");
	answer("ocre 1 ok\nexit_code=0\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "end 0\ndata 1 4\nsix\nend 2\nend 1\nocre 1 ok\nexit_code=0\n\n");
}

/* A container that was started before still has the files */
static void test_files_stay_open(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 logs\nid=web\nstreams=inside\n\nmore 1 100\nmore 2 100\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 logs\nid=web\n\n");
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");
	send_to(files[1], "log");
	send_to(server, "ocre 1 ok\n\n");
	close_fd(&server);
	TEST_ASSERT_TRUE(run());
	assert_received(client, "data 1 3\nlogend 1\nend 2\nocre 1 ok\n\n");
}

/* The server sees this in the same way as for a local client. The container must not see it before it is killed, so its
 * files stay open until then.
 */
static void test_client_gone(void)
{
	char byte;

	connect_client(NULL);
	send_to(client, "ocre 1 start\nid=web\nstreams=inside\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 start\nid=web\n\n");
	close_fd(&client);
	TEST_ASSERT_TRUE(run());
	assert_closed(server);
	TEST_ASSERT_EQUAL_INT(0, fcntl(files[0], F_SETFL, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(-1, read(files[0], &byte, 1));
	TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
	TEST_ASSERT_EQUAL_INT(1, write(files[1], "x", 1));

	/* The container ends */

	close_fd(&files[1]);
	TEST_ASSERT_TRUE(run());
	close_fd(&files[0]);
	TEST_ASSERT_TRUE(run());
	close_fd(&files[2]);
	TEST_ASSERT_FALSE(run());
	tearDown();
	setUp();

	/* It goes on, and keeps the files */

	connect_client(NULL);
	send_to(client, "ocre 1 start\nid=web\nkeep=1\nstreams=inside\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 start\nid=web\nkeep=1\n\n");
	close_fd(&client);
	TEST_ASSERT_TRUE(run());
	now += 1999;
	TEST_ASSERT_TRUE(run());
	now++;
	TEST_ASSERT_FALSE(run());
	assert_closed(files[0]);
	TEST_ASSERT_EQUAL_INT(-1, write(files[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);
	tearDown();
	setUp();

	/* There are no files */

	connect_client(NULL);
	send_to(client, "ocre 1 wait\nid=web\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 wait\nid=web\n\n");
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
	assert_closed(server);
}

static void test_invalid_block(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 attach\nid=web\nstreams=inside\n\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 attach\nid=web\n\n");
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");
	send_to(client, "data 0 99999\n");
	TEST_ASSERT_TRUE(run());
	assert_closed(server);
	assert_closed(client);
}

/* Without an answer, the client must not get anything that looks like one */
static void test_server_crashed(void)
{
	connect_client(NULL);
	send_to(client, "ocre 1 start\nid=web\nstreams=inside\n\nmore 1 100\nmore 2 100\n");
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 start\nid=web\n\n");
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");
	answer("");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "end 0\nend 1\nend 2\n");
	assert_finished();
}

/* The request was already received by somebody else */
static void test_received_request(void)
{
	struct ocre_ipc_message received = {.request = OCRE_IPC_LOAD};

	ocre_ipc_add(&received, "name", "a:1");
	ocre_ipc_add(&received, "url", "http://x/a.tar");
	ocre_ipc_add(&received, "streams", "inside");
	connect_client(&received);
	ocre_ipc_clear(&received);
	receive_request("ocre 1 load\nname=a:1\nurl=http://x/a.tar\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 ok\n\nmore 0 " WINDOW_TEXT "\n");

	/* This bridge is only for one request, and tells it */

	send_to(client, "more 1 9\nmore 2 9\n");
	TEST_ASSERT_TRUE(run());
	answer("ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(run());
	assert_received(client, "end 0\nend 1\nend 2\nocre 1 ok\n\nocre 1 error closing\n\n");
	assert_half_closed(client);
	close_fd(&client);
	TEST_ASSERT_FALSE(run());
}

static void check_refused(const char *text, const char *expected)
{
	connect_client(NULL);
	send_to(client, text);
	TEST_ASSERT_TRUE(run());
	assert_received(client, expected);

	/* If the request was not valid, the client maybe sees another beginning of the next one */

	if (strstr(expected, "error failed")) {
		assert_next_request();
	} else {
		assert_finished();
	}

	tearDown();
	setUp();
}

static void test_refused(void)
{
	check_refused("GET / HTTP/1.1\r\n\r\n\n\n",
		      "ocre 1 error malformed\nmessage=This is not a message of Ocre\n\n");
	check_refused("ocre 1 start\nid=a\nstreams=outside\n\n",
		      "ocre 1 error malformed\nmessage=The field 'streams' can only be inside\n\n");
	check_refused("ocre 1 kill\nid=a\nstreams=inside\n\n",
		      "ocre 1 error unknown_field\nmessage=The request 'kill' has no field 'streams'\n\n");
	check_refused("ocre 1 start\nid=a\nstreams=inside\ndirect_stdin=1\n\n",
		      "ocre 1 error malformed\nmessage=A container cannot use the files of a client itself if they "
		      "are in the connection\n\n");

	/* The same if the request was already received */

	struct ocre_ipc_message received = {.request = OCRE_IPC_START};

	ocre_ipc_add(&received, "streams", "inside");
	ocre_ipc_add(&received, "direct_stdout", "1");
	connect_client(&received);
	ocre_ipc_clear(&received);
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 error malformed\nmessage=A container cannot use the files of a client itself "
				"if they are in the connection\n\n");
}

/* Others could read a password that comes from another computer without encryption */
static void test_login(void)
{
	static const char login[] = "ocre 1 login\nregistry=a.b\nuser=c\npassword=d\n\n";
	static const char *const public[] = {"192.168.1.10", "128.0.0.1", "2001:db8::7", "::ffff:127.0.0.1", "?"};
	static const char *const local[] = {
		"127.0.0.1", "127.1.2.3",
#ifdef HAS_IPV6
		"::1",
#endif
#ifndef OCRE_TEST_BOARD_DIRECTORY
		NULL, /* A local socket. The clients of a board are always in a network. */
#endif
	};

	for (size_t i = 0; i < sizeof(public) / sizeof(public[0]); i++) {
		peer = public[i];
		check_refused(login, "ocre 1 error failed\nmessage=A password can only be sent with a key, because "
				     "others could read it\n\n");
	}

	for (size_t i = 0; i < sizeof(local) / sizeof(local[0]); i++) {
		peer = local[i];
		connect_client(NULL);
		send_to(client, login);
		TEST_ASSERT_TRUE_MESSAGE(run(), local[i]);
		receive_request(login);
		tearDown();
		setUp();
	}
}

static void test_failures(void)
{
	static const char start[] = "ocre 1 start\nid=a\nstreams=inside\n\n";

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		pipes_before_failure = i;
		check_refused(start, "ocre 1 error failed\nmessage=Failed to create a pipe\n\n");
	}

	fail_connect = true;
	check_refused(start, "ocre 1 error failed\nmessage=Failed to send the request to the server\n\n");

	/* With less memory, it either works or there is an answer, but nothing crashes or is lost */

	for (int i = 1, failed = 1; failed; i++) {
		connect_client(NULL);
		send_to(client, start);
		fail_alloc_start(i);
		run();
		failed = fail_alloc_stop();
		tearDown();
		setUp();
	}

	fail_alloc_start(1);
	TEST_ASSERT_NULL(ocre_bridge_create(&ops, 0, NULL, NULL, now));
}

/* Everybody who knows the name has this key. It is only for this test. */
static int find_key(void *arg, const char *name, struct ocre_platform_tls_key *key)
{
	(void)arg;
	*key = (struct ocre_platform_tls_key){.key = "0123456789"};
	strncpy(key->name, name, OCRE_PLATFORM_TLS_NAME_MAX);

	return 0;
}

/* The end of the encryption comes before the end of the connection. The bridge must not close it between them. */
static void test_end_of_encryption(void)
{
	int ends[2];
	char text[100] = {0};
	struct ocre_platform_tls_key key;
	enum ocre_platform_tls_status status = OCRE_PLATFORM_TLS_WANT_WRITE;

	make_connection(ends);
	never_wait(ends);
	client = ends[0];
	find_key(NULL, "laptop", &key);

	struct ocre_platform_tls *tls = ocre_platform_tls_open(client, &key, NULL, NULL);
	struct ocre_platform_tls *server_tls = ocre_platform_tls_open(ends[1], NULL, find_key, NULL);

	TEST_ASSERT_NOT_NULL(tls);
	TEST_ASSERT_NOT_NULL(server_tls);
	bridge = ocre_bridge_create(&ops, ends[1], server_tls, NULL, now);
	TEST_ASSERT_NOT_NULL(bridge);

	for (int i = 0; i < 10 && status != OCRE_PLATFORM_TLS_READY; i++) {
		status = ocre_platform_tls_handshake(tls);
		TEST_ASSERT_TRUE(run());
	}

	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_READY, status);
	TEST_ASSERT_EQUAL_INT(13, ocre_platform_tls_send(tls, "ocre 1 info\n\n", 13));
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 info\n\n");

	/* The client has the whole answer, but the server did not close its side yet */

	send_to(server, "ocre 1 ok\n\n");
	TEST_ASSERT_TRUE(run());
	TEST_ASSERT_EQUAL_INT(11, ocre_platform_tls_receive(tls, text, sizeof(text)));
	TEST_ASSERT_EQUAL_STRING("ocre 1 ok\n\n", text);
	ocre_platform_tls_shutdown(tls);
	ocre_platform_tls_close(tls);
	TEST_ASSERT_TRUE(run());
	assert_received(client, "");
	assert_closed(server);

	/* Now the connection itself */

	close_fd(&client);
	TEST_ASSERT_FALSE(run());
}

static void test_timeouts(void)
{
	/* The request does not come */

	connect_client(NULL);
	send_to(client, "ocre 1 info\n");
	now += 9999;
	TEST_ASSERT_TRUE(run());
	now++;
	TEST_ASSERT_FALSE(run());
	assert_closed(client);
	tearDown();
	setUp();

	/* There is no limit for how long the server can take. But the client has to read the answer. */

	connect_client(NULL);
	send_to(client, "ocre 1 wait\nid=a\n\n");
	TEST_ASSERT_TRUE(run());
	now += 1000000000;
	TEST_ASSERT_TRUE(run());
	receive_request("ocre 1 wait\nid=a\n\n");
	TEST_ASSERT_EQUAL_INT(0, fcntl(server, F_SETFL, O_NONBLOCK));

	do {
		TEST_ASSERT_TRUE(run());
	} while (write(server, "0123456789", 10) > 0);

	now += 10000;
	TEST_ASSERT_FALSE(run());
	assert_closed(server);
	tearDown();
	setUp();

	/* It has the last answer, but does not close the connection */

	connect_client(NULL);
	send_to(client, "ocre 2 info\n\n");
	TEST_ASSERT_TRUE(run());
	now += 499;
	TEST_ASSERT_TRUE(run());
	assert_received(client, "ocre 1 error version\nmessage=ocred speaks version 1 of the protocol, and the client "
				"speaks version 2\n\n");
	assert_received(client, "");
	now++;
	TEST_ASSERT_TRUE(run());
	assert_half_closed(client);
	now += 1999;
	TEST_ASSERT_TRUE(run());
	now++;
	TEST_ASSERT_FALSE(run());
	assert_closed(client);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_without_streams);
	RUN_TEST(test_server_is_busy);
	RUN_TEST(test_streams);
	RUN_TEST(test_input_after_the_end);
	RUN_TEST(test_next_request_too_early);
	RUN_TEST(test_end);
	RUN_TEST(test_removed_key);
	RUN_TEST(test_server_keeps_connection);
	RUN_TEST(test_short_output);
	RUN_TEST(test_files_stay_open);
	RUN_TEST(test_client_gone);
	RUN_TEST(test_invalid_block);
	RUN_TEST(test_server_crashed);
	RUN_TEST(test_received_request);
	RUN_TEST(test_refused);
	RUN_TEST(test_login);
	RUN_TEST(test_failures);
	RUN_TEST(test_end_of_encryption);
	RUN_TEST(test_timeouts);
	return UNITY_END();
}
