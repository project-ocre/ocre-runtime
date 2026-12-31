/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Sockets of the IPC, as defined in <ocre/ipc/transport.h> */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>

#include "files.h"
#include "worker.h"

/* The kernel can be interrupted by a signal, or handle less than what we asked for */

ssize_t __real_sendmsg(int s, const struct msghdr *msg, int flags);
ssize_t __real_recvmsg(int s, struct msghdr *msg, int flags);

static int interrupts = 0;
static size_t max_chunk = 0;
static int sendmsg_with_control = 0;

static struct iovec limit(const struct iovec *iov)
{
	struct iovec ret = *iov;

	if (max_chunk && ret.iov_len > max_chunk) {
		ret.iov_len = max_chunk;
	}

	return ret;
}

ssize_t __wrap_sendmsg(int s, const struct msghdr *msg, int flags)
{
	if (interrupts) {
		interrupts--;
		errno = EINTR;
		return -1;
	}

	struct msghdr copy = *msg;
	struct iovec iov = limit(msg->msg_iov);
	copy.msg_iov = &iov;
	sendmsg_with_control += msg->msg_controllen > 0;

	return __real_sendmsg(s, &copy, flags);
}

ssize_t __wrap_recvmsg(int s, struct msghdr *msg, int flags)
{
	if (interrupts) {
		interrupts--;
		errno = EINTR;
		return -1;
	}

	return __real_recvmsg(s, msg, flags);
}

static int sockets[2];
static int fds_before;

static void close_socket(int i)
{
	if (sockets[i] >= 0) {
		close(sockets[i]);
		sockets[i] = -1;
	}
}

void setUp(void)
{
	interrupts = 0;
	max_chunk = 0;
	sendmsg_with_control = 0;
	fds_before = count_open_fds();
	tmp_dir_create();
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sockets));
}

void tearDown(void)
{
	close_socket(0);
	close_socket(1);
	tmp_dir_remove();
	TEST_ASSERT_EQUAL_INT_MESSAGE(fds_before, count_open_fds(), "File descriptors were leaked");
}

/* Check that both descriptors are the same open file, and close the received one */
static void check_and_close_fd(int sent, int received)
{
	struct stat st_sent, st_received;

	TEST_ASSERT_NOT_EQUAL(sent, received);
	TEST_ASSERT_EQUAL_INT(0, fstat(sent, &st_sent));
	TEST_ASSERT_EQUAL_INT(0, fstat(received, &st_received));
	TEST_ASSERT_TRUE(st_sent.st_ino == st_received.st_ino && st_sent.st_dev == st_received.st_dev);
	TEST_ASSERT_TRUE(fcntl(received, F_GETFD) & FD_CLOEXEC);
	close(received);
}

static void open_files(int *fds, int count)
{
	for (int i = 0; i < count; i++) {
		char name[2] = {(char)('a' + i), '\0'};

		tmp_write(name, name, 1);
		fds[i] = open(tmp_path(name), O_RDONLY);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fds[i]);
	}
}

static void close_files(const int *fds, int count)
{
	for (int i = 0; i < count; i++) {
		close(fds[i]);
	}
}

/* Send and receive */

static void test_send_and_receive(void)
{
	uint8_t buffer[16];
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"hello", 5, NULL, 0));
	TEST_ASSERT_EQUAL_INT(5, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), fds, &fd_count));
	TEST_ASSERT_EQUAL_MEMORY("hello", buffer, 5);
	TEST_ASSERT_EQUAL_size_t(0, fd_count);
}

static void test_receive_in_parts(void)
{
	uint8_t buffer[16];
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"hello", 5, NULL, 0));
	TEST_ASSERT_FALSE(ocre_platform_local_is_read(sockets[0]));
	TEST_ASSERT_EQUAL_INT(2, ocre_platform_local_receive(sockets[1], buffer, 2, fds, &fd_count));
	TEST_ASSERT_FALSE(ocre_platform_local_is_read(sockets[0]));
	TEST_ASSERT_EQUAL_INT(3,
			      ocre_platform_local_receive(sockets[1], buffer + 2, sizeof(buffer) - 2, fds, &fd_count));
	TEST_ASSERT_TRUE(ocre_platform_local_is_read(sockets[0]));
	TEST_ASSERT_EQUAL_MEMORY("hello", buffer, 5);
}

static void test_send_fds(void)
{
	int sent[OCRE_IPC_STDIO_COUNT];

	open_files(sent, OCRE_IPC_STDIO_COUNT);

	for (size_t count = 0; count <= OCRE_IPC_STDIO_COUNT; count++) {
		uint8_t buffer[4];
		int received[OCRE_IPC_STDIO_COUNT];
		size_t fd_count = 0;

		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, sent, count));
		TEST_ASSERT_EQUAL_INT(
			1, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count));
		TEST_ASSERT_EQUAL_size_t(count, fd_count);

		for (size_t i = 0; i < count; i++) {
			check_and_close_fd(sent[i], received[i]);
		}
	}

	close_files(sent, OCRE_IPC_STDIO_COUNT);
}

static void test_send_too_many_fds_fails(void)
{
	const int fds[OCRE_IPC_STDIO_COUNT + 1] = {0, 1, 2, 2};
	uint8_t buffer[4];

	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(
		0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, fds, OCRE_IPC_STDIO_COUNT + 1));
	TEST_ASSERT_NOT_EQUAL(0, errno);
	TEST_ASSERT_EQUAL_INT(-1, recv(sockets[1], buffer, sizeof(buffer), MSG_DONTWAIT));
}

/* The peer can send more than one message with descriptors */
static void test_receive_too_many_fds(void)
{
	int sent[OCRE_IPC_STDIO_COUNT];
	int received[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	uint8_t buffer[4];

	open_files(sent, OCRE_IPC_STDIO_COUNT);

	/* 2, then 3 more. Only 1 of these fits. */

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, sent, 2));
	TEST_ASSERT_EQUAL_INT(1, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count));
	TEST_ASSERT_EQUAL_size_t(2, fd_count);

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"y", 1, sent, 3));
	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0,
				  ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count));
	TEST_ASSERT_EQUAL_INT(EPROTO, errno);

	/* The caller has to close the ones that it got */

	TEST_ASSERT_EQUAL_size_t(OCRE_IPC_STDIO_COUNT, fd_count);

	check_and_close_fd(sent[0], received[0]);
	check_and_close_fd(sent[1], received[1]);
	check_and_close_fd(sent[0], received[2]);
	close_files(sent, OCRE_IPC_STDIO_COUNT);

	/* tearDown() checks that the others were closed */
}

/* This process cannot open more files. This is not an error of the peer. */
static void test_receive_without_free_fds(void)
{
	int sent[OCRE_IPC_STDIO_COUNT];
	int received[OCRE_IPC_STDIO_COUNT];
	uint8_t buffer[4];
	struct rlimit old, limit;

	open_files(sent, OCRE_IPC_STDIO_COUNT);
	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old));

	const int next = dup(sent[0]);

	TEST_ASSERT_EQUAL_INT(0, close(next));

	for (int free_count = 0; free_count <= OCRE_IPC_STDIO_COUNT; free_count++) {
		size_t fd_count = 0;

		TEST_ASSERT_EQUAL_INT(
			0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, sent, OCRE_IPC_STDIO_COUNT));
		limit = old;
		limit.rlim_cur = next + free_count;
		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));
		errno = 0;

		const ssize_t n = ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count);
		const int error = errno;

		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old));
		TEST_ASSERT_EQUAL_INT(free_count == OCRE_IPC_STDIO_COUNT ? 1 : -1, n);
		TEST_ASSERT_EQUAL_INT(free_count == OCRE_IPC_STDIO_COUNT ? 0 : EMFILE, error);
		TEST_ASSERT_EQUAL_size_t(free_count, fd_count);

		for (size_t i = 0; i < fd_count; i++) {
			check_and_close_fd(sent[i], received[i]);
		}
	}

	close_files(sent, OCRE_IPC_STDIO_COUNT);
}

struct transfer {
	int fd;
	const uint8_t *data;
	size_t len;
	const int *fds;
	size_t fd_count;
};

static int send_worker(void *arg)
{
	const struct transfer *t = arg;

	return ocre_platform_local_send(t->fd, t->data, t->len, t->fds, t->fd_count);
}

/* It does not fit in the buffer of the socket, so it has to block and continue later */
static void check_large_send(size_t size)
{
	uint8_t *data = malloc(size);
	uint8_t *received = malloc(size);
	int sent_fd, received_fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	size_t total = 0;

	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_NOT_NULL(received);

	for (size_t i = 0; i < size; i++) {
		data[i] = (uint8_t)(i * 7 + i / 253);
	}

	open_files(&sent_fd, 1);

	struct transfer t = {.fd = sockets[0], .data = data, .len = size, .fds = &sent_fd, .fd_count = 1};
	struct worker sender;
	worker_start(&sender, send_worker, &t);

	while (total < size) {
		ssize_t n = ocre_platform_local_receive(sockets[1], received + total, size - total, received_fds,
							&fd_count);
		if (n <= 0) {
			break;
		}
		total += n;
	}

	close_socket(1);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&sender));
	TEST_ASSERT_EQUAL_size_t(size, total);
	TEST_ASSERT_EQUAL_INT(0, memcmp(data, received, size));

	/* Only along with the first byte */

	TEST_ASSERT_EQUAL_size_t(1, fd_count);
	TEST_ASSERT_EQUAL_INT(1, sendmsg_with_control);
	check_and_close_fd(sent_fd, received_fds[0]);

	close(sent_fd);
	free(data);
	free(received);
}

static void test_send_more_than_the_socket_buffer(void)
{
	check_large_send(3 * 1024 * 1024);
}

static void test_send_in_small_parts(void)
{
	max_chunk = 3;
	check_large_send(1000);
}

static void test_interrupted_by_signals(void)
{
	uint8_t buffer[16];
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;

	interrupts = 3;
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"hello", 5, NULL, 0));
	TEST_ASSERT_EQUAL_INT(0, interrupts);

	interrupts = 3;
	TEST_ASSERT_EQUAL_INT(5, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), fds, &fd_count));
	TEST_ASSERT_EQUAL_INT(0, interrupts);
	TEST_ASSERT_EQUAL_MEMORY("hello", buffer, 5);
}

static void test_closed_by_the_peer(void)
{
	uint8_t buffer[16];
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;

	/* What was sent before is still there, and then the end */

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"bye", 3, NULL, 0));
	close_socket(0);
	TEST_ASSERT_EQUAL_INT(3, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), fds, &fd_count));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), fds, &fd_count));

	/* This must fail, and not kill the process with a SIGPIPE */

	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_send(sockets[1], (const uint8_t *)"x", 1, NULL, 0));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);
}

static void test_receive_error(void)
{
	uint8_t buffer[16];
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;

	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_receive(-1, buffer, sizeof(buffer), fds, &fd_count));
	TEST_ASSERT_EQUAL_INT(EBADF, errno);
	TEST_ASSERT_EQUAL_size_t(0, fd_count);
}

/* Address and connection */

static void test_address(void)
{
	struct sockaddr_un address;
	char longest[sizeof(address.sun_path)];
	char too_long[sizeof(address.sun_path) + 1];

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_address("/tmp/x.sock", &address));
	TEST_ASSERT_EQUAL_INT(AF_UNIX, address.sun_family);
	TEST_ASSERT_EQUAL_STRING("/tmp/x.sock", address.sun_path);

	memset(longest, 'a', sizeof(longest));
	longest[sizeof(longest) - 1] = '\0';
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_address(longest, &address));
	TEST_ASSERT_EQUAL_STRING(longest, address.sun_path);

	memset(too_long, 'a', sizeof(too_long));
	too_long[sizeof(too_long) - 1] = '\0';
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_address(too_long, &address));

	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_address("", &address));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_address(NULL, &address));
}

static int listen_at(const char *path)
{
	struct sockaddr_un address;

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_address(path, &address));

	int s = socket(AF_UNIX, SOCK_STREAM, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	TEST_ASSERT_EQUAL_INT(0, bind(s, (struct sockaddr *)&address, sizeof(address)));
	TEST_ASSERT_EQUAL_INT(0, listen(s, 1));

	return s;
}

static void test_connect_errors(void)
{
	char too_long[200];

	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_connect(tmp_path("missing")));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);

	/* The daemon crashed, and the socket is still there */

	close(listen_at(tmp_path("socket")));
	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_connect(tmp_path("socket")));
	TEST_ASSERT_EQUAL_INT(ECONNREFUSED, errno);

	memset(too_long, 'a', sizeof(too_long));
	too_long[sizeof(too_long) - 1] = '\0';
	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_connect(too_long));
	TEST_ASSERT_NOT_EQUAL(0, errno);
}

/* Complete call. This is a daemon that serves only one request. */

struct daemon {
	int listener;
	const char *answer; /**< NULL to close the connection without an answer */

	enum ocre_ipc_error error;
	struct ocre_ipc_message request;
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count;
};

static int daemon_worker(void *arg)
{
	struct daemon *d = arg;
	static char buffer[OCRE_IPC_REQUEST_MAX];
	size_t received = 0;

	int s = accept(d->listener, NULL, NULL);
	if (s < 0) {
		return -1;
	}

	while (!ocre_ipc_find_end(buffer, received)) {
		ssize_t n = ocre_platform_local_receive(s, buffer + received, sizeof(buffer) - received, d->fds,
							&d->fd_count);
		if (n <= 0) {
			close(s);
			return -1;
		}
		received += n;
	}

	d->error = ocre_ipc_decode(buffer, received, false, &d->request);

	/* One byte at a time, so the client has to put it together */

	for (const char *c = d->answer; c && *c; c++) {
		if (send(s, c, 1, MSG_NOSIGNAL) != 1) {
			break;
		}
	}

	close(s);

	return 0;
}

#define ASSERT_ERROR(expected, error)                                                                                  \
	do {                                                                                                           \
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, (error)->code);                                               \
		TEST_ASSERT_EQUAL_STRING(expected, (error)->text);                                                     \
		ocre_error_clear(error);                                                                               \
	} while (0)

static int call(const char *text, const int *fds, struct daemon *d, struct ocre_ipc_message *answer,
		struct ocre_error *error)
{
	struct ocre_ipc_message request = {.request = OCRE_IPC_START};
	struct worker server;

	ocre_ipc_add(&request, "id", "my-id");

	memset(d, 0, sizeof(*d));
	d->listener = listen_at(tmp_path("socket"));
	d->answer = text;

	worker_start(&server, daemon_worker, d);
	int result = ocre_ipc_call(tmp_path("socket"), NULL, &request, fds, NULL, answer, error);
	int server_result = worker_join(&server);
	close(d->listener);
	unlink(tmp_path("socket"));

	TEST_ASSERT_EQUAL_INT(0, server_result);
	TEST_ASSERT_EQUAL_INT(OCRE_IPC_OK, d->error);
	TEST_ASSERT_EQUAL(OCRE_IPC_START, d->request.request);
	TEST_ASSERT_EQUAL_STRING("my-id", ocre_ipc_get(&d->request, "id"));
	ocre_ipc_clear(&d->request);
	ocre_ipc_clear(&request);

	return result;
}

static void test_call(void)
{
	struct ocre_ipc_message answer;
	struct daemon d;
	int sent[OCRE_IPC_STDIO_COUNT];

	open_files(sent, OCRE_IPC_STDIO_COUNT);

	TEST_ASSERT_EQUAL_INT(0, call("ocre 1 ok\nexit_code=7\ntext=some\\ntext\n\n", sent, &d, &answer, NULL));
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
	TEST_ASSERT_EQUAL_STRING("7", ocre_ipc_get(&answer, "exit_code"));
	TEST_ASSERT_EQUAL_STRING("some\ntext", ocre_ipc_get(&answer, "text"));
	ocre_ipc_clear(&answer);

	TEST_ASSERT_EQUAL_size_t(OCRE_IPC_STDIO_COUNT, d.fd_count);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		check_and_close_fd(sent[i], d.fds[i]);
	}

	close_files(sent, OCRE_IPC_STDIO_COUNT);
}

/* A list has no limit, and the client does not know how long it is */
static void test_call_receives_a_large_answer(void)
{
	const int count = 3000;
	struct ocre_ipc_message answer;
	struct daemon d;
	int found = 0;
	char *text = malloc(64 + count * 32);

	TEST_ASSERT_NOT_NULL(text);

	int len = sprintf(text, "ocre 1 ok\n");

	for (int i = 0; i < count; i++) {
		len += sprintf(text + len, "id=container-%06d\n", i);
	}

	strcpy(text + len, "\n");

	TEST_ASSERT_EQUAL_INT(0, call(text, NULL, &d, &answer, NULL));
	TEST_ASSERT_EQUAL_size_t(0, d.fd_count);

	for (const char *field = NULL; (field = ocre_ipc_next(&answer, field)); found++) {
		TEST_ASSERT_EQUAL_INT(found, atoi(field + strlen("id=container-")));
	}

	TEST_ASSERT_EQUAL_INT(count, found);
	ocre_ipc_clear(&answer);
	free(text);
}

static void test_call_invalid_answers(void)
{
	static const struct {
		const char *text;
		const char *message;
	} answers[] = {
		{NULL, "The connection was closed before the answer"},
		{"garbage\n\n", "Invalid answer: This is not a message of Ocre"},
		{"ocre 1 containers\n\n", "Invalid answer: This is not an answer"},
		{"ocre 1 ok\nno field\n\n", "Invalid answer: There is a line without '='"},
		{"ocre 1 ok\nid=a\n", "The connection was closed before the answer"},
		{"ocre 2 error version\n\n",
		 "Invalid answer: ocred speaks version 2 of the protocol, and the client speaks version 1"},
	};

	for (size_t i = 0; i < sizeof(answers) / sizeof(answers[0]); i++) {
		struct ocre_ipc_message answer;
		struct daemon d;
		struct ocre_error error = {0};

		TEST_ASSERT_LESS_THAN_INT(0, call(answers[i].text, NULL, &d, &answer, &error));
		ASSERT_ERROR(answers[i].message, &error);

		/* The caller has nothing else to show */

		TEST_ASSERT_NULL(ocre_ipc_next(&answer, NULL));
		ocre_ipc_clear(&answer);
	}
}

static void *receive_and_close(void *arg)
{
	char c;
	const int fd = *(const int *)arg;

	/* There is still something to read, so the other end gets an error */

	TEST_ASSERT_EQUAL_INT(1, read(fd, &c, 1));
	close(fd);

	return NULL;
}

/* The caller can have another way to get the result, so there is no error */
static void test_exchange_disconnected(void)
{
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

	/* Before the request is sent, or after it */

	for (int i = 0; i < 2; i++) {
		int pair[2];
		struct ocre_ipc_message answer;
		pthread_t thread;

		TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pair));

		if (i == 0) {
			close(pair[1]);
		} else {
			TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, receive_and_close, &pair[1]));
		}

		struct ocre_error error = {0};

		int result = ocre_ipc_exchange(pair[0], &request, NULL, -1, NULL, &answer, &error);

		if (i == 1) {
			pthread_join(thread, NULL);
		}

		TEST_ASSERT_EQUAL_INT(1, result);
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
		TEST_ASSERT_NULL(error.text);
		ocre_ipc_clear(&answer);
		close(pair[0]);
	}
}

/* The other end does not want to read the request, for example because it is busy. It tells why. */
static void test_exchange_answer_without_reading(void)
{
	static const char text[] = "ocre 1 error busy\n\n";
	int pair[2];
	struct ocre_error error = {0};
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
	TEST_ASSERT_EQUAL_INT(strlen(text), write(pair[1], text, strlen(text)));
	close(pair[1]);

	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_exchange(pair[0], &request, NULL, -1, NULL, &answer, &error));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_BUSY, answer.error);
	ocre_ipc_clear(&answer);
	close(pair[0]);
}

/* Who has sent the request to us is gone, so nobody wants the answer of the other end anymore */
static void test_exchange_client_gone(void)
{
	int pair[2];
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
	close_socket(1);

	struct ocre_error error = {0};

	TEST_ASSERT_LESS_THAN_INT(0, ocre_ipc_exchange(pair[0], &request, NULL, sockets[0], NULL, &answer, &error));
	ASSERT_ERROR("The client does not wait anymore", &error);
	ocre_ipc_clear(&answer);
	close(pair[0]);
	close(pair[1]);
}

static void handle_alarm(int signum)
{
	(void)signum;
}

/* The daemon never answers, and the user wants to leave */
static void test_call_ended_by_a_signal(void)
{
	sigset_t alarms, wait_mask;
	struct sigaction old_action;
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};
	const struct sigaction action = {.sa_handler = handle_alarm};
	const struct itimerval soon = {.it_value = {.tv_usec = 100000}};

	int listener = listen_at(tmp_path("socket"));

	/* The signal can also come before we wait for it. It is not lost. */

	sigemptyset(&alarms);
	sigaddset(&alarms, SIGALRM);
	pthread_sigmask(SIG_BLOCK, &alarms, &wait_mask);
	sigaction(SIGALRM, &action, &old_action);

	for (int i = 0; i < 2; i++) {
		if (i == 0) {
			setitimer(ITIMER_REAL, &soon, NULL);
		} else {
			raise(SIGALRM);
		}

		struct ocre_ipc_wait wait = {.mask = &wait_mask, .cancel_fd = -1};

		struct ocre_error error = {0};

		TEST_ASSERT_LESS_THAN_INT(
			0, ocre_ipc_call(tmp_path("socket"), NULL, &request, NULL, &wait, &answer, &error));
		ASSERT_ERROR("Interrupted by a signal", &error);
		TEST_ASSERT_FALSE(wait.cancelled);
		ocre_ipc_clear(&answer);
	}

	sigaction(SIGALRM, &old_action, NULL);
	pthread_sigmask(SIG_SETMASK, &wait_mask, NULL);
	close(listener);
}

struct slow_daemon {
	int listener;
	int cancel;   /* What to write to when there is a request, or -1 */
	bool answers; /* Before this */
	bool stalls;  /* After the first half of the answer */
};

static void *slow_daemon(void *arg)
{
	char c;
	const struct slow_daemon *d = arg;
	static const char answer[] = "ocre 1 ok\n\n";
	const int s = accept(d->listener, NULL, NULL);

	TEST_ASSERT_EQUAL_INT(1, recv(s, &c, 1, 0));

	if (d->stalls) {
		TEST_ASSERT_EQUAL_INT(5, send(s, answer, 5, MSG_NOSIGNAL));
	}

	if (d->answers) {
		TEST_ASSERT_EQUAL_INT(strlen(answer), send(s, answer, strlen(answer), MSG_NOSIGNAL));
	}

	if (d->cancel >= 0) {
		TEST_ASSERT_EQUAL_INT(1, write(d->cancel, "x", 1));
	}

	/* Until the client closes its end */

	while (recv(s, &c, 1, 0) > 0) {
	}

	close(s);

	return NULL;
}

/* The daemon stops in the middle of its answer. The user can still leave. */
static void test_half_an_answer_and_a_signal(void)
{
	sigset_t alarms, wait_mask;
	pthread_t thread;
	struct sigaction old_action;
	struct ocre_error error = {0};
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};
	const struct sigaction action = {.sa_handler = handle_alarm};
	const struct itimerval soon = {.it_value = {.tv_usec = 200000}};
	int listener = listen_at(tmp_path("socket"));
	struct slow_daemon daemon = {.listener = listener, .cancel = -1, .stalls = true};

	sigemptyset(&alarms);
	sigaddset(&alarms, SIGALRM);
	pthread_sigmask(SIG_BLOCK, &alarms, &wait_mask);
	sigaction(SIGALRM, &action, &old_action);

	struct ocre_ipc_wait wait = {.mask = &wait_mask, .cancel_fd = -1};

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, slow_daemon, &daemon));
	setitimer(ITIMER_REAL, &soon, NULL);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_ipc_call(tmp_path("socket"), NULL, &request, NULL, &wait, &answer, &error));
	ASSERT_ERROR("Interrupted by a signal", &error);
	pthread_join(thread, NULL);
	ocre_ipc_clear(&answer);
	sigaction(SIGALRM, &old_action, NULL);
	pthread_sigmask(SIG_SETMASK, &wait_mask, NULL);
	close(listener);
}

static void test_call_cancelled(void)
{
	enum {
		BEFORE,
		DURING,
		CLOSED,
		ANSWERED,
		CASES
	};

	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};
	int listener = listen_at(tmp_path("socket"));

	for (int i = 0; i < CASES; i++) {
		int ends[2];
		pthread_t thread;
		struct ocre_ipc_message answer;

		TEST_ASSERT_EQUAL_INT(0, pipe(ends));

		struct ocre_ipc_wait wait = {.cancel_fd = ends[0]};
		struct slow_daemon daemon = {
			.listener = listener,
			.cancel = i == DURING ? ends[1] : -1,
			.answers = i == ANSWERED,
		};

		if (i == BEFORE) {
			TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		} else if (i == CLOSED) {
			close(ends[1]);
		}

		TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, slow_daemon, &daemon));

		struct ocre_error error = {0};
		const int rc = ocre_ipc_call(tmp_path("socket"), NULL, &request, NULL, &wait, &answer, &error);

		pthread_join(thread, NULL);

		TEST_ASSERT_EQUAL_INT(i == ANSWERED ? 0 : -1, rc);
		TEST_ASSERT_EQUAL_INT(i != ANSWERED, wait.cancelled);

		/* This is not an error */

		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
		TEST_ASSERT_NULL(error.text);

		ocre_ipc_clear(&answer);
		close(ends[0]);

		if (i != CLOSED) {
			close(ends[1]);
		}
	}

	close(listener);
}

/* A daemon with several connections. "answers" has what it sends after each request, one connection after the other. A
 * NULL closes the connection, and a second one is the end.
 */
struct long_daemon {
	int listener;
	const char *const *answers;
	int requests[OCRE_IPC_MAX_TRIES]; /* How many each connection had */
};

static int long_daemon(void *arg)
{
	struct long_daemon *d = arg;
	const char *const *answer = d->answers;

	for (int i = 0; *answer; i++, answer++) {
		const int s = accept(d->listener, NULL, NULL);

		for (; *answer; answer++) {
			char buffer[1000];
			size_t len = 0;

			/* An empty text is for a connection that is closed before the request */

			while (**answer && !ocre_ipc_find_end(buffer, len)) {
				const ssize_t n = recv(s, buffer + len, sizeof(buffer) - len, 0);

				if (n <= 0) {
					close(s);
					return 1;
				}

				len += n;
			}

			d->requests[i] += **answer != '\0';
			TEST_ASSERT_EQUAL_INT(strlen(*answer), send(s, *answer, strlen(*answer), MSG_NOSIGNAL));
		}

		close(s);
	}

	return 0;
}

static struct long_daemon served;
static struct worker long_daemon_thread;

static void start_long_daemon(const char *const *answers)
{
	served = (struct long_daemon){.listener = listen_at(tmp_path("socket")), .answers = answers};
	worker_start(&long_daemon_thread, long_daemon, &served);
}

static void end_long_daemon(void)
{
	TEST_ASSERT_EQUAL_INT(0, worker_join(&long_daemon_thread));
	close(served.listener);
	unlink(tmp_path("socket"));
}

/* Returns the number of the answer. Negative if it failed, and then there is an error. */
static int call_again(int *idle, struct ocre_error *error)
{
	int number = -1;
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

	if (!ocre_ipc_call(tmp_path("socket"), idle, &request, NULL, NULL, &answer, error)) {
		const char *text = ocre_ipc_get(&answer, "version");

		number = text ? atoi(text) : 0;
	}

	ocre_ipc_clear(&answer);

	return number;
}

static void wait_until_closed(int s)
{
	struct pollfd pfd = {.fd = s, .events = POLLIN};

	TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 5000));
}

static void test_many_requests(void)
{
	static const char *const answers[] = {"ocre 1 ok\nversion=1\n\n", "ocre 1 error not_found\n\n",
					      "ocre 1 ok\nversion=3\n\n", NULL, NULL};
	int idle = -1;
	struct ocre_error error = {0};

	start_long_daemon(answers);
	TEST_ASSERT_EQUAL_INT(1, call_again(&idle, &error));

	const int first = idle;

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, first);
	TEST_ASSERT_EQUAL_INT(0, call_again(&idle, &error));
	TEST_ASSERT_EQUAL_INT(first, idle);
	TEST_ASSERT_EQUAL_INT(3, call_again(&idle, &error));
	TEST_ASSERT_EQUAL_INT(first, idle);
	close(idle);
	end_long_daemon();
	TEST_ASSERT_EQUAL_INT(3, served.requests[0]);
}

/* The daemon does not want another request on this connection. The client sees it before or after it has sent one. */
static void test_closed_between_requests(void)
{
	static const char *const before[] = {"ocre 1 ok\nversion=1\n\n", NULL, "ocre 1 ok\nversion=2\n\n", NULL, NULL};
	static const char *const after[] = {
		"ocre 1 ok\nversion=1\n\n", "ocre 1 error closing\n\n", NULL, "ocre 1 ok\nversion=2\n\n", NULL, NULL};

	for (int i = 0; i < 2; i++) {
		int idle = -1;
		struct ocre_error error = {0};

		start_long_daemon(i ? after : before);
		TEST_ASSERT_EQUAL_INT(1, call_again(&idle, &error));

		if (!i) {
			wait_until_closed(idle);
		}

		TEST_ASSERT_EQUAL_INT(2, call_again(&idle, &error));
		TEST_ASSERT_NULL(error.text);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, idle);
		close(idle);
		end_long_daemon();
		TEST_ASSERT_EQUAL_INT(1, served.requests[1]);
	}
}

/* Without the answer that it is closing, the daemon could have done what we want. So there is no other try. */
static void test_lost_after_a_request(void)
{
	static const char *const lost[] = {"ocre 1 ok\nversion=1\n\n", "ocre 1", NULL, NULL};
	static const char *const ending[] = {"ocre 1 error closing\n\n",
					     NULL,
					     "ocre 1 error closing\n\n",
					     NULL,
					     "ocre 1 error closing\n\n",
					     NULL,
					     "ocre 1 error closing\n\n",
					     NULL,
					     "ocre 1 error closing\n\n",
					     NULL,
					     NULL};
	static const char *const busy[] = {"ocre 1 error closing\n\n", NULL, "ocre 1 ok\nversion=2\n\n", NULL, NULL};
	int idle = -1;
	struct ocre_error error = {0};

	start_long_daemon(lost);
	TEST_ASSERT_EQUAL_INT(1, call_again(&idle, &error));
	TEST_ASSERT_EQUAL_INT(-1, call_again(&idle, &error));
	ASSERT_ERROR("The connection was closed before the answer", &error);
	TEST_ASSERT_EQUAL_INT(-1, idle);
	end_long_daemon();
	TEST_ASSERT_EQUAL_INT(2, served.requests[0]);

	/* A connection can also be closed like this when it is new. But do not try again forever. */

	start_long_daemon(busy);
	TEST_ASSERT_EQUAL_INT(2, call_again(&idle, &error));
	close(idle);
	idle = -1;
	end_long_daemon();

	start_long_daemon(ending);
	TEST_ASSERT_EQUAL_INT(-1, call_again(&idle, &error));
	ASSERT_ERROR("The connection was closed before the answer", &error);
	TEST_ASSERT_EQUAL_INT(-1, idle);
	end_long_daemon();

	for (int i = 0; i < OCRE_IPC_MAX_TRIES; i++) {
		TEST_ASSERT_EQUAL_INT(1, served.requests[i]);
	}
}

/* Another process can have a copy of the connection. The daemon has to know that we do not wait anymore. */
static void test_cancelled_with_a_copy(void)
{
	int ends[2];
	int cancel[2];
	char buffer[100];
	struct ocre_error error = {0};
	struct ocre_ipc_message answer;
	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
	TEST_ASSERT_EQUAL_INT(0, pipe(cancel));
	close(cancel[1]);

	int idle = ends[0];
	const int copy = dup(idle);
	struct ocre_ipc_wait wait = {.cancel_fd = cancel[0]};

	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_call(tmp_path("socket"), &idle, &request, NULL, &wait, &answer, &error));
	TEST_ASSERT_TRUE(wait.cancelled);
	TEST_ASSERT_EQUAL_INT(-1, idle);
	TEST_ASSERT_EQUAL_INT(13, recv(ends[1], buffer, sizeof(buffer), MSG_DONTWAIT));
	TEST_ASSERT_EQUAL_INT(0, recv(ends[1], buffer, sizeof(buffer), MSG_DONTWAIT));
	close(copy);
	close(ends[1]);
	close(cancel[0]);
}

/* After these, the daemon closes the connection */
static void test_last_answers(void)
{
	static const char *const answers[] = {
		"ocre 1 error malformed\n\n",
		"ocre 1 error version\n\n",
		"ocre 1 error unknown_request\n\n",
		"ocre 1 error unknown_field\n\n",
		"ocre 1 error too_large\n\n",
		"ocre 1 error busy\n\n",
		"ocre 1 ok\n\nocre 1 error closing\n\n",
	};

	for (size_t i = 0; i < sizeof(answers) / sizeof(answers[0]); i++) {
		int idle = -1;
		struct ocre_error error = {0};
		const char *const script[] = {answers[i], NULL, NULL};

		start_long_daemon(script);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, call_again(&idle, &error), answers[i]);
		end_long_daemon();

		/* The last one can also come later. Then the next call sees it. */

		if (i + 1 < sizeof(answers) / sizeof(answers[0])) {
			TEST_ASSERT_EQUAL_INT_MESSAGE(-1, idle, answers[i]);
		} else if (idle >= 0) {
			close(idle);
		}
	}
}

static void test_call_cannot_be_sent(void)
{
	struct ocre_ipc_message request = {.request = OCRE_IPC_KILL};
	struct ocre_ipc_message answer;
	static char large[OCRE_IPC_REQUEST_MAX + 1];
	struct ocre_error error = {0};
	char expected[256];

	/* Nobody is listening */

	ocre_ipc_add(&request, "id", "my-id");
	TEST_ASSERT_LESS_THAN_INT(0, ocre_ipc_call(tmp_path("missing"), NULL, &request, NULL, NULL, &answer, &error));
	snprintf(expected, sizeof(expected),
		 "Failed to connect to the daemon at '%s': No such file or directory. Is it running?",
		 tmp_path("missing"));
	ASSERT_ERROR(expected, &error);
	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);

	/* Too large */

	memset(large, 'a', sizeof(large) - 1);
	request.request = OCRE_IPC_KILL;
	ocre_ipc_add(&request, "id", large);

	int listener = listen_at(tmp_path("socket"));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_ipc_call(tmp_path("socket"), NULL, &request, NULL, NULL, &answer, &error));
	ASSERT_ERROR("Failed to send the request: it is too large", &error);
	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);

	close(listener);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_send_and_receive);
	RUN_TEST(test_receive_in_parts);
	RUN_TEST(test_send_fds);
	RUN_TEST(test_send_too_many_fds_fails);
	RUN_TEST(test_receive_too_many_fds);
	RUN_TEST(test_receive_without_free_fds);
	RUN_TEST(test_send_more_than_the_socket_buffer);
	RUN_TEST(test_send_in_small_parts);
	RUN_TEST(test_interrupted_by_signals);
	RUN_TEST(test_closed_by_the_peer);
	RUN_TEST(test_receive_error);
	RUN_TEST(test_address);
	RUN_TEST(test_connect_errors);
	RUN_TEST(test_call);
	RUN_TEST(test_call_receives_a_large_answer);
	RUN_TEST(test_call_invalid_answers);
	RUN_TEST(test_exchange_disconnected);
	RUN_TEST(test_exchange_answer_without_reading);
	RUN_TEST(test_exchange_client_gone);
	RUN_TEST(test_call_ended_by_a_signal);
	RUN_TEST(test_half_an_answer_and_a_signal);
	RUN_TEST(test_call_cancelled);
	RUN_TEST(test_many_requests);
	RUN_TEST(test_closed_between_requests);
	RUN_TEST(test_lost_after_a_request);
	RUN_TEST(test_cancelled_with_a_copy);
	RUN_TEST(test_last_answers);
	RUN_TEST(test_call_cannot_be_sent);
	return UNITY_END();
}
