/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The server of the control sockets, as defined in src/programs/daemon/ocred/server.h. The supervisor of each container
 * has one. Without a daemon, the clients of the user talk to it directly, so it has to refuse what is wrong.
 *
 * The clients are in the same thread as the server, so everything always happens in the same order.
 */

#define _GNU_SOURCE

#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/protocol.h>

#include "files.h"
#include "../../../src/programs/daemon/ocred/server.h"

#define MAX_CLIENTS 8

#define WAIT	    "ocre 1 wait\nid=c\n\n"
#define KILL	    "ocre 1 kill\nid=c\n\n"
#define START	    "ocre 1 start\nid=c\n\n"

static struct server server;
static int clients[MAX_CLIENTS];
static size_t client_count;
static int open_fds;

static enum ocre_ipc_request last_request;
static int request_count;
static int disconnected_count;

static void on_request(struct client *client, const struct ocre_ipc_message *request)
{
	last_request = request->request;
	request_count++;

	if (ocre_ipc_get_info(request->request)->waits) {
		client->state = CLIENT_WAITING;
	} else {
		ocred_server_respond(client, &(struct ocre_ipc_message){0});
	}
}

static void on_disconnected(const struct client *client)
{
	(void)client;

	disconnected_count++;
}

void setUp(void)
{
	server = (struct server){
		.listener = -1,
		.request = on_request,
		.disconnected = on_disconnected,
	};

	client_count = 0;
	last_request = OCRE_IPC_NONE;
	request_count = 0;
	disconnected_count = 0;
	open_fds = count_open_fds();
}

void tearDown(void)
{
	for (size_t i = 0; i < client_count; i++) {
		if (clients[i] >= 0) {
			close(clients[i]);
		}
	}

	/* All of them are gone, so it closes everything that it got */

	ocred_server_drain(&server);
	free(server.pfds);

	TEST_ASSERT_NULL(server.clients);
	TEST_ASSERT_EQUAL_INT(open_fds, count_open_fds());
}

/* Serve everything that is there, and do not wait */
static void serve(void)
{
	/* The first time it gets the request, and the second time it sends the answer */

	for (int i = 0; i < 2; i++) {
		ocred_server_process(&server, NULL, 0, 0);
	}
}

static size_t add_client(void)
{
	int sockets[2];

	TEST_ASSERT_LESS_THAN_size_t(MAX_CLIENTS, client_count);
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets));
	TEST_ASSERT_EQUAL_INT(0, ocred_server_add_client(&server, sockets[1]));

	clients[client_count] = sockets[0];

	return client_count++;
}

/* Send a request together with some file descriptors. ocre_platform_local_send() would not send too many. */
static void send_request(size_t client, const char *request, size_t fd_count)
{
	int fds[OCRE_IPC_STDIO_COUNT + 2];
	union {
		struct cmsghdr header;
		char buffer[CMSG_SPACE(sizeof(fds))];
	} control = {0};

	struct iovec iov = {.iov_base = (char *)request, .iov_len = strlen(request)};
	struct msghdr message = {.msg_iov = &iov, .msg_iovlen = 1};

	TEST_ASSERT_LESS_OR_EQUAL_size_t(sizeof(fds) / sizeof(fds[0]), fd_count);

	if (fd_count) {
		for (size_t i = 0; i < fd_count; i++) {
			fds[i] = STDERR_FILENO;
		}

		message.msg_control = &control;
		message.msg_controllen = CMSG_SPACE(fd_count * sizeof(int));

		struct cmsghdr *header = CMSG_FIRSTHDR(&message);
		header->cmsg_level = SOL_SOCKET;
		header->cmsg_type = SCM_RIGHTS;
		header->cmsg_len = CMSG_LEN(fd_count * sizeof(int));
		memcpy(CMSG_DATA(header), fds, fd_count * sizeof(int));
	}

	TEST_ASSERT_EQUAL_INT(strlen(request), sendmsg(clients[client], &message, 0));
}

static void assert_answer(size_t client, enum ocre_ipc_error expected)
{
	char data[256];
	struct ocre_ipc_message answer;

	const ssize_t len = recv(clients[client], data, sizeof(data), MSG_DONTWAIT);
	TEST_ASSERT_GREATER_THAN_INT(0, len);

	TEST_ASSERT_EQUAL(expected, ocre_ipc_decode(data, len, true, &answer) ? OCRE_IPC_ERROR_FAILED : answer.error);
	ocre_ipc_clear(&answer);

	/* There is only one answer, and then the server closes the connection */

	TEST_ASSERT_EQUAL_INT(0, recv(clients[client], data, sizeof(data), MSG_DONTWAIT));
}

static void assert_no_answer(size_t client)
{
	char byte;

	TEST_ASSERT_LESS_THAN_INT(0, recv(clients[client], &byte, 1, MSG_DONTWAIT));
}

static void test_request(void)
{
	const size_t client = add_client();

	send_request(client, KILL, 0);
	serve();

	assert_answer(client, OCRE_IPC_OK);
	TEST_ASSERT_EQUAL(OCRE_IPC_KILL, last_request);
}

static void test_not_a_request(void)
{
	const size_t client = add_client();

	send_request(client, "GET / HTTP/1.1\n\n", 0);
	serve();

	assert_answer(client, OCRE_IPC_ERROR_MALFORMED);
	TEST_ASSERT_EQUAL_INT(0, request_count);
}

/* "start" needs the input and the output of the container, and nothing else needs files */
static void test_wrong_number_of_files(void)
{
	static const struct {
		const char *request;
		size_t fd_count;
	} cases[] = {
		{START, 0}, {START, OCRE_IPC_STDIO_COUNT - 1}, {START, OCRE_IPC_STDIO_COUNT + 2},
		{KILL, 1},  {KILL, OCRE_IPC_STDIO_COUNT},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const size_t client = add_client();

		send_request(client, cases[i].request, cases[i].fd_count);
		serve();
		assert_answer(client, OCRE_IPC_ERROR_MALFORMED);
	}

	TEST_ASSERT_EQUAL_INT(0, request_count);

	const size_t client = add_client();

	send_request(client, START, OCRE_IPC_STDIO_COUNT);
	serve();
	assert_no_answer(client);
	TEST_ASSERT_EQUAL(OCRE_IPC_START, last_request);
}

/* The ones that wait can use half of the file descriptors. The others are for who wants to end the container. */
static void test_too_many_waiting(void)
{
	struct rlimit old;
	const rlim_t maximum = MAX_CLIENTS / 2;

	/* Everything is open before the limit, so nothing needs another file descriptor. But the limit is also the one
	 * of ppoll(), which needs a place for the listener too.
	 */

	for (int i = 0; i < MAX_CLIENTS - 1; i++) {
		add_client();
	}

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old));
	const struct rlimit limit = {.rlim_cur = maximum * 2, .rlim_max = old.rlim_max};
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));

	for (size_t i = 0; i < maximum + 1; i++) {
		send_request(i, WAIT, 0);
		serve();
	}

	/* The next one is served at once */

	send_request(maximum + 1, KILL, 0);
	serve();

	/* If one is gone, there is a place again */

	close(clients[0]);
	clients[0] = -1;
	serve();
	send_request(maximum + 2, WAIT, 0);
	serve();

	/* Before anything can fail, because the limit is for the other tests too */

	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old));

	for (size_t i = 1; i < maximum; i++) {
		assert_no_answer(i);
	}

	assert_answer(maximum, OCRE_IPC_ERROR_BUSY);
	assert_answer(maximum + 1, OCRE_IPC_OK);
	assert_no_answer(maximum + 2);
	TEST_ASSERT_EQUAL_INT(1, disconnected_count);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_request);
	RUN_TEST(test_not_a_request);
	RUN_TEST(test_wrong_number_of_files);
	RUN_TEST(test_too_many_waiting);
	return UNITY_END();
}
