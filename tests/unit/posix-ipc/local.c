/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The local connections of Linux and NuttX, as defined in <ocre/platform/local.h>. They are sockets. The files are sent
 * with SCM_RIGHTS. Zephyr has something else, which is tested in tests/system/zephyr/shell. transport.c is for all of
 * them.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>

#include "files.h"
#include "known_bug.h"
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

static void test_send_fds(void)
{
	int sent[OCRE_PLATFORM_LOCAL_FILES];

	open_files(sent, OCRE_PLATFORM_LOCAL_FILES);

	for (size_t count = 0; count <= OCRE_PLATFORM_LOCAL_FILES; count++) {
		uint8_t buffer[4];
		int received[OCRE_PLATFORM_LOCAL_FILES];
		size_t fd_count = 0;

		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, sent, count));
		TEST_ASSERT_EQUAL_INT(
			1, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count));
		TEST_ASSERT_EQUAL_size_t(count, fd_count);

		for (size_t i = 0; i < count; i++) {
			check_and_close_fd(sent[i], received[i]);
		}
	}

	close_files(sent, OCRE_PLATFORM_LOCAL_FILES);
}

/* The peer can send more than one message with descriptors */
static void test_receive_too_many_fds(void)
{
	int sent[OCRE_PLATFORM_LOCAL_FILES];
	int received[OCRE_PLATFORM_LOCAL_FILES];
	size_t fd_count = 0;
	uint8_t buffer[4];

	open_files(sent, OCRE_PLATFORM_LOCAL_FILES);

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

	TEST_ASSERT_EQUAL_size_t(OCRE_PLATFORM_LOCAL_FILES, fd_count);

	check_and_close_fd(sent[0], received[0]);
	check_and_close_fd(sent[1], received[1]);
	check_and_close_fd(sent[0], received[2]);
	close_files(sent, OCRE_PLATFORM_LOCAL_FILES);

	/* tearDown() checks that the others were closed */
}

/* This process cannot open more files. This is not an error of the peer. */
static void test_receive_without_free_fds(void)
{
#ifdef __NuttX__
	KNOWN_BUG("NuttX does not tell that a file was not received");
#endif

	int sent[OCRE_PLATFORM_LOCAL_FILES];
	int received[OCRE_PLATFORM_LOCAL_FILES];
	uint8_t buffer[4];
	struct rlimit old, limit;

	open_files(sent, OCRE_PLATFORM_LOCAL_FILES);
	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old));

	const int next = dup(sent[0]);

	TEST_ASSERT_EQUAL_INT(0, close(next));

	for (int free_count = 0; free_count <= OCRE_PLATFORM_LOCAL_FILES; free_count++) {
		size_t fd_count = 0;

		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"x", 1, sent,
								  OCRE_PLATFORM_LOCAL_FILES));
		limit = old;
		limit.rlim_cur = next + free_count;
		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));
		errno = 0;

		const ssize_t n = ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), received, &fd_count);
		const int error = errno;

		TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old));
		TEST_ASSERT_EQUAL_INT(free_count == OCRE_PLATFORM_LOCAL_FILES ? 1 : -1, n);
		TEST_ASSERT_EQUAL_INT(free_count == OCRE_PLATFORM_LOCAL_FILES ? 0 : EMFILE, error);
		TEST_ASSERT_EQUAL_size_t(free_count, fd_count);

		for (size_t i = 0; i < fd_count; i++) {
			check_and_close_fd(sent[i], received[i]);
		}
	}

	close_files(sent, OCRE_PLATFORM_LOCAL_FILES);
}

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define LARGE 20000 /* The buffer has 1 KB, and it has to be in the memory two times */
#else
#define LARGE (3 * 1024 * 1024)
#endif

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
	int sent_fd, received_fds[OCRE_PLATFORM_LOCAL_FILES];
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
	check_large_send(LARGE);
}

static void test_send_in_small_parts(void)
{
	max_chunk = 3;
	check_large_send(1000);
}

static void test_interrupted_by_signals(void)
{
	uint8_t buffer[16];
	int fds[OCRE_PLATFORM_LOCAL_FILES];
	size_t fd_count = 0;

	interrupts = 3;
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(sockets[0], (const uint8_t *)"hello", 5, NULL, 0));
	TEST_ASSERT_EQUAL_INT(0, interrupts);

	interrupts = 3;
	TEST_ASSERT_EQUAL_INT(5, ocre_platform_local_receive(sockets[1], buffer, sizeof(buffer), fds, &fd_count));
	TEST_ASSERT_EQUAL_INT(0, interrupts);
	TEST_ASSERT_EQUAL_MEMORY("hello", buffer, 5);
}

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
	TEST_ASSERT_EQUAL_INT(0, listen(s, 8));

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
#ifdef __NuttX__
	TEST_ASSERT_EQUAL_INT(ENOENT, errno); /* There, its name is gone with it */
#else
	TEST_ASSERT_EQUAL_INT(ECONNREFUSED, errno);
#endif

	memset(too_long, 'a', sizeof(too_long));
	too_long[sizeof(too_long) - 1] = '\0';
	errno = 0;
	TEST_ASSERT_LESS_THAN_INT(0, ocre_platform_local_connect(too_long));
	TEST_ASSERT_NOT_EQUAL(0, errno);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_send_fds);
	RUN_TEST(test_receive_too_many_fds);
	RUN_TEST(test_receive_without_free_fds);
	RUN_TEST(test_send_more_than_the_socket_buffer);
	RUN_TEST(test_send_in_small_parts);
	RUN_TEST(test_interrupted_by_signals);
	RUN_TEST(test_address);
	RUN_TEST(test_connect_errors);
	return UNITY_END();
}
