/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver tcp_client. It finds the names that the test knows, and connects to servers in this process. */

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include "fail_alloc.h"
#include "files.h"
#include "mounted.h"
#include "worker.h"

/* Names. For each of them, getaddrinfo() gives the addresses 127.0.0.1 to 127.0.0.COUNT, or an error. */

struct answer {
	int addresses;
	int error;
};

static struct answer answer; /* Use gate_lock */

/* Each name waits in getaddrinfo() while the gate is closed */

static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed = PTHREAD_COND_INITIALIZER;
static bool gate_closed;
static int waiting; /* How many are in getaddrinfo() */
static int most;    /* The largest number of them */
static int finished;

static int fail_thread;
static int fail_alloc_in_thread;
static int fail_sockets; /* So many calls to socket() fail */

int __real_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **result);
int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg);
int __real_socket(int domain, int type, int protocol);

static struct addrinfo *make_addresses(int count, const char *port)
{
	struct addrinfo *first = NULL, **next = &first;

	for (int i = 1; i <= count; i++) {
		const struct addrinfo hints = {
			.ai_family = AF_INET, .ai_socktype = SOCK_STREAM, .ai_flags = AI_NUMERICHOST};
		char host[16];

		snprintf(host, sizeof(host), "127.0.0.%d", i);
		if (__real_getaddrinfo(host, port, &hints, next)) {
			abort();
		}

		next = &(*next)->ai_next;
	}

	return first;
}

int __wrap_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **result)
{
	if (hints->ai_flags & AI_NUMERICHOST) {
		return __real_getaddrinfo(host, port, hints, result);
	}

	pthread_mutex_lock(&gate_lock);
	waiting++;
	most = waiting > most ? waiting : most;
	pthread_cond_broadcast(&gate_changed);

	while (gate_closed) {
		pthread_cond_wait(&gate_changed, &gate_lock);
	}

	const struct answer now = answer;

	waiting--;
	finished++;
	pthread_cond_broadcast(&gate_changed);
	pthread_mutex_unlock(&gate_lock);

	/* The mount must still exist. Unity is only for the thread of the test. */

	if (strcmp(host, "name")) {
		abort();
	}

	if (now.error) {
		return now.error;
	}

	*result = make_addresses(now.addresses, port);

	return 0;
}

static void *(*thread_function)(void *);

static void *failing_thread(void *arg)
{
	fail_alloc_start(__atomic_load_n(&fail_alloc_in_thread, __ATOMIC_SEQ_CST));

	return thread_function(arg);
}

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg)
{
	if (fail_thread) {
		return EAGAIN;
	}

	if (__atomic_load_n(&fail_alloc_in_thread, __ATOMIC_SEQ_CST)) {
		thread_function = function;
		function = failing_thread;
	}

	return __real_pthread_create(thread, attr, function, arg);
}

int __wrap_socket(int domain, int type, int protocol)
{
	if (fail_sockets) {
		fail_sockets--;
		errno = EMFILE;
		return -1;
	}

	return __real_socket(domain, type, protocol);
}

static void set_gate(bool closed)
{
	pthread_mutex_lock(&gate_lock);
	gate_closed = closed;
	pthread_cond_broadcast(&gate_changed);
	pthread_mutex_unlock(&gate_lock);
}

static void wait_until(const int *number, int value)
{
	pthread_mutex_lock(&gate_lock);

	while (*number != value) {
		pthread_cond_wait(&gate_changed, &gate_lock);
	}

	pthread_mutex_unlock(&gate_lock);
}

static void set_answer(int addresses, int error)
{
	pthread_mutex_lock(&gate_lock);
	answer = (struct answer){.addresses = addresses, .error = error};
	pthread_mutex_unlock(&gate_lock);
}

static int fds_before;

void setUp(void)
{
	set_answer(1, 0);
	pthread_mutex_lock(&gate_lock);
	waiting = most = finished = 0;
	pthread_mutex_unlock(&gate_lock);
	fds_before = count_open_fds();
}

void tearDown(void)
{
	fail_alloc_stop();
	fail_thread = fail_sockets = 0;
	__atomic_store_n(&fail_alloc_in_thread, 0, __ATOMIC_SEQ_CST);
	set_gate(false);
	wait_until(&waiting, 0);
	mounted_destroy();

	/* The thread that watches the sockets closes its event a moment later */

	for (int i = 0; i < 500 && count_open_fds() != fds_before; i++) {
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_INT(fds_before, count_open_fds());
}

/* Listens on 127.0.0.HOST, with a new port if it is 0 */

static int listen_on(int host, int *port)
{
	struct sockaddr_in address = {
		.sin_family = AF_INET,
		.sin_addr.s_addr = htonl(INADDR_LOOPBACK - 1 + host),
		.sin_port = htons(*port),
	};
	socklen_t len = sizeof(address);
	int fd = __real_socket(AF_INET, SOCK_STREAM, 0);

	TEST_ASSERT_EQUAL_INT(0, bind(fd, (struct sockaddr *)&address, len));
	TEST_ASSERT_EQUAL_INT(0, listen(fd, 8));
	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, (struct sockaddr *)&address, &len));
	*port = ntohs(address.sin_port);

	return fd;
}

static void mount_client(const char *host, int port)
{
	char device[64];

	snprintf(device, sizeof(device), "tcp_client,dst=%s,port=%d", host, port);
	TEST_ASSERT_TRUE(mounted_create(device));
}

static struct ocre_vfs_file *open_client(bool nonblock)
{
	return mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, nonblock);
}

static void test_options(void)
{
	static const char *const invalid[] = {
		"tcp_client",
		"tcp_client,dst=name",
		"tcp_client,port=80",
		"tcp_client,dst,port=80",
		"tcp_client,dst=,port=80",
		"tcp_client,dst=name,port",
		"tcp_client,dst=name,port=0",
		"tcp_client,dst=name,port=65536",
		"tcp_client,dst=name,port=http",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}

	for (int i = 1; i <= 2; i++) {
		/* After the text, the options, the path and the list of mounts */

		fail_alloc_start(4 + i);
		TEST_ASSERT_FALSE(mounted_create("tcp_client,dst=name,port=80"));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}
}

static void check_echo(struct ocre_vfs_file *file, int listener)
{
	char buffer[8] = "";
	int64_t timeout;

	/* Without waiting in open(), it only continues when somebody asks */

	while (!(ocre_vfs_poll(file, &timeout) & OCRE_VFS_WRITE)) {
	}

	int client = accept(listener, NULL, NULL);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, client);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, sizeof(buffer), 0, true, NULL));
	TEST_ASSERT_EQUAL_INT(4, mounted_write(file, "ping"));
	TEST_ASSERT_EQUAL_INT(4, recv(client, buffer, sizeof(buffer), 0));
	TEST_ASSERT_EQUAL_INT(4, send(client, "pong", 4, 0));
	TEST_ASSERT_EQUAL_INT(4, ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_STRING("pong", buffer);
	close(client);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL));
}

static void test_address(void)
{
	struct ocre_vfs_stat st;
	int port = 0;
	int listener = listen_on(1, &port);
	char device[64];

	/* A number does not need a thread. Zeros in front of the port are also valid. */

	fail_thread = 1;
	snprintf(device, sizeof(device), "tcp_client,dst=127.0.0.1,port=00%d", port);
	TEST_ASSERT_TRUE(mounted_create(device));

	struct ocre_vfs_file *file = open_client(true);

	fail_thread = 0;
	check_echo(file, listener);
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_SOCKET_STREAM, st.type);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));
	ocre_vfs_close(file);
	close(listener);
}

static void test_name(void)
{
	int port = 0;
	int listener = listen_on(1, &port);

	mount_client("name", port);

	/* With and without waiting */

	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *file = open_client(i);

		check_echo(file, listener);
		ocre_vfs_close(file);
	}

	close(listener);
}

/* Nobody listens on the first address */

static void test_next_address(void)
{
	int port = 0;
	int listener = listen_on(2, &port);

	set_answer(2, 0);
	mount_client("name", port);

	struct ocre_vfs_file *file = open_client(false);

	check_echo(file, listener);
	ocre_vfs_close(file);

	/* There is no socket for the first one */

	fail_sockets = 1;
	file = open_client(false);
	check_echo(file, listener);
	ocre_vfs_close(file);
	close(listener);
}

static int open_waiting(void *arg)
{
	struct ocre_vfs_file *file;
	const int rc = mounted_open(OCRE_VFS_READ | OCRE_VFS_WRITE, false, &file);

	if (!rc) {
		ocre_vfs_close(file);
	}

	return rc;
}

static void test_errors(void)
{
	static const struct {
		int error, expected;
	} cases[] = {
		{EAI_NONAME, -EHOSTUNREACH},
		/* This one must not look like -EAGAIN, which means to wait */
		{EAI_AGAIN, -EHOSTUNREACH},
		{EAI_MEMORY, -ENOMEM},
		{EAI_FAIL, -EHOSTUNREACH},
	};
	int port = 0;
	char byte;

	close(listen_on(1, &port));
	mount_client("name", port);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int64_t timeout;

		set_answer(0, cases[i].error);
		TEST_ASSERT_EQUAL_INT(cases[i].expected, open_waiting(NULL));

		/* Without waiting, the functions tell it later, each time. If it was already known, open() would fail.
		 */

		set_gate(true);

		struct ocre_vfs_file *file = open_client(true);

		set_gate(false);

		while (!ocre_vfs_poll(file, &timeout)) {
		}

		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP, ocre_vfs_poll(file, &timeout));

		for (int j = 0; j < 2; j++) {
			TEST_ASSERT_EQUAL_INT(cases[i].expected, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
			TEST_ASSERT_EQUAL_INT(cases[i].expected, mounted_write(file, "x"));
		}

		TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
		ocre_vfs_close(file);
	}

	set_answer(1, 0);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, open_waiting(NULL));

	/* The last error counts */

	set_answer(2, 0);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, open_waiting(NULL));
	fail_sockets = 2;
	TEST_ASSERT_EQUAL_INT(-EMFILE, open_waiting(NULL));
	set_answer(0, 0);
	TEST_ASSERT_EQUAL_INT(-EHOSTUNREACH, open_waiting(NULL));
}

static void test_no_resources(void)
{
	mount_client("name", 80);

	/* The error of the function is EAGAIN, which would mean to wait */

	fail_thread = 1;
	TEST_ASSERT_EQUAL_INT(-EMFILE, open_waiting(NULL));
	fail_thread = 0;
	__atomic_store_n(&fail_alloc_in_thread, 1, __ATOMIC_SEQ_CST);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, open_waiting(NULL));
	__atomic_store_n(&fail_alloc_in_thread, 0, __ATOMIC_SEQ_CST);

	/* After the two of the core */

	fail_alloc_start(3);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, open_waiting(NULL));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

static void test_shutdown(void)
{
	int port = 0;
	int listener = listen_on(1, &port);
	char byte;

	mount_client("127.0.0.1", port);

	struct ocre_vfs_file *file = open_client(false);
	int client = accept(listener, NULL, NULL);

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_shutdown(file, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(0, recv(client, &byte, 1, 0));
	TEST_ASSERT_EQUAL_INT(-EPIPE, mounted_write(file, "x"));
	TEST_ASSERT_EQUAL_INT(1, send(client, "x", 1, 0));
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_READ));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	ocre_vfs_close(file);

	file = open_client(false);
	close(client);
	client = accept(listener, NULL, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_READ | OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(0, recv(client, &byte, 1, 0));
	ocre_vfs_close(file);
	close(client);
	close(listener);
}

/* The other side ends the connection with an error */

static void test_reset(void)
{
	const struct linger linger = {.l_onoff = 1};
	int64_t timeout;
	int port = 0;
	int listener = listen_on(1, &port);

	mount_client("127.0.0.1", port);

	struct ocre_vfs_file *file = open_client(false);
	int client = accept(listener, NULL, NULL);
	char byte;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	setsockopt(client, SOL_SOCKET, SO_LINGER, &linger, sizeof(linger));
	close(client);

	while (!(ocre_vfs_poll(file, &timeout) & OCRE_VFS_HANGUP)) {
	}

	TEST_ASSERT_EQUAL_INT(-ECONNRESET, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(-EPIPE, mounted_write(file, "x"));
	ocre_vfs_close(file);
	close(listener);
}

/* Who has the connection when the thread finishes, frees it. The sanitizer checks this. */

static void test_close_while_resolving(void)
{
	mount_client("name", 1);
	set_gate(true);

	struct ocre_vfs_file *file = open_client(true);

	wait_until(&waiting, 1);
	ocre_vfs_close(file);
	set_gate(false);
	wait_until(&finished, 1);

	/* And while a thread waits in open(). First, the other one has to end, or it would give its answer to this one.
	 */

	struct worker worker;

	usleep(50000);
	set_gate(true);
	worker_start(&worker, open_waiting, NULL);
	wait_until(&waiting, 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_interrupt(mounted_vfs);
	TEST_ASSERT_EQUAL_INT(-EINTR, worker_join(&worker));
}

/* The thread cannot be interrupted, so there is only one for each mount, whatever the container does */

static void test_one_thread(void)
{
	struct ocre_vfs_file *files[4];
	int64_t timeout;
	int port = 0;
	int listener = listen_on(1, &port);

	mount_client("name", port);
	set_gate(true);

	/* It goes on for the files that are closed */

	for (int i = 0; i < 50; i++) {
		ocre_vfs_close(open_client(true));
	}

	for (int i = 0; i < 4; i++) {
		files[i] = open_client(true);
	}

	wait_until(&waiting, 1);
	usleep(50000);
	TEST_ASSERT_EQUAL_INT(1, most);

	/* The first, the last and one in the middle, in the order of the driver */

	ocre_vfs_close(files[3]);
	ocre_vfs_close(files[1]);

	/* All the others get the answer of the same thread */

	set_gate(false);

	for (int i = 0; i < 4; i += 2) {
		while (!ocre_vfs_poll(files[i], &timeout)) {
		}

		TEST_ASSERT_EQUAL_INT(1, mounted_write(files[i], "x"));
	}

	TEST_ASSERT_EQUAL_INT(1, finished);

	/* The addresses are still valid for the second one */

	ocre_vfs_close(files[0]);
	TEST_ASSERT_EQUAL_INT(1, mounted_write(files[2], "x"));
	ocre_vfs_close(files[2]);

	/* The next time, the name is looked up again, because it can have another address */

	ocre_vfs_close(open_client(false));
	TEST_ASSERT_EQUAL_INT(2, finished);
	TEST_ASSERT_EQUAL_INT(1, most);
	close(listener);
}

/* All of them fail together */

static void test_shared_error(void)
{
	struct ocre_vfs_file *files[3];
	int64_t timeout;
	char byte;

	set_answer(0, EAI_NONAME);
	mount_client("name", 1);
	set_gate(true);

	for (int i = 0; i < 3; i++) {
		files[i] = open_client(true);
	}

	set_gate(false);

	for (int i = 0; i < 3; i++) {
		while (!ocre_vfs_poll(files[i], &timeout)) {
		}

		TEST_ASSERT_EQUAL_INT(-EHOSTUNREACH, ocre_vfs_read(files[i], &byte, 1, 0, false, NULL));
		ocre_vfs_close(files[i]);
	}

	TEST_ASSERT_EQUAL_INT(1, finished);
}

/* The container is removed while the thread is still there. It uses the name of the server. */

static void test_unmount_while_resolving(void)
{
	set_gate(true);

	/* Another container with the same server has its own thread */

	for (int i = 1; i <= 2; i++) {
		mount_client("name", 1);
		ocre_vfs_close(open_client(true));
		ocre_vfs_close(open_client(true));
		wait_until(&waiting, i);
		mounted_destroy();
	}

	set_gate(false);
	wait_until(&finished, 2);

	/* Let them end, or the sanitizer could see their memory as lost */

	usleep(50000);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_address);
	RUN_TEST(test_name);
	RUN_TEST(test_next_address);
	RUN_TEST(test_errors);
	RUN_TEST(test_no_resources);
	RUN_TEST(test_shutdown);
	RUN_TEST(test_reset);
	RUN_TEST(test_close_while_resolving);
	RUN_TEST(test_one_thread);
	RUN_TEST(test_shared_error);
	RUN_TEST(test_unmount_while_resolving);

	return UNITY_END();
}
