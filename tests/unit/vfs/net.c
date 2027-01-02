/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The drivers tcp_client, tcp_server and net. They find the names that the test knows, and connect to servers in this
 * process. */

#define _GNU_SOURCE /* EAI_NODATA */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/config.h>

#include "fail_alloc.h"
#include "files.h"
#include "known_bug.h"
#include "mounted.h"
#include "worker.h"

/* Names. For each of them, getaddrinfo() gives COUNT times the address 127.0.0.1, or an error. For the name
 * "name-other", it gives another address after them. */

struct answer {
	int addresses;
	int error;
};

/* Not every system has this error */
#ifndef EAI_NODATA
#define EAI_NODATA EAI_NONAME
#endif

/* A server for everybody has IPv4 and IPv6, except on NuttX: there, one socket for TCP cannot have both */
#ifdef __NuttX__
#define TCP_HAS_BOTH false
#else
#define TCP_HAS_BOTH true
#endif

/* The largest datagram. A board does not have so many buffers. */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define DATAGRAM_MAX 1000
#else
#define DATAGRAM_MAX 65507
#endif

static struct answer answer; /* Use gate_lock */
static const char *other_address;
static bool different_addresses; /* 127.0.0.1 to 127.0.0.COUNT. A board can only connect to the first one. */

/* Each name waits in getaddrinfo() while the gate is closed, or only this one */

static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed = PTHREAD_COND_INITIALIZER;
static bool gate_closed;
static const char *gate_name;
static int waiting;  /* How many are in getaddrinfo() */
static int most;     /* The largest number of them */
static int finished; /* The same, but how many have left it */
static int started;  /* The threads that the driver and the tests have created */
static int ended;    /* How many of them have returned, so nothing of them is in use anymore */

static int fail_thread;
static int fail_alloc_in_thread;
static int fail_sockets; /* So many calls to socket() fail */

static int fail_ip6;	  /* If not 0, sockets for IPv6 fail with this */
static int fail_both;	  /* A socket for IPv6 cannot be for IPv4 too */
static int fail_bind_ip6; /* The same for bind() */
static int fail_interface;
static int fail_accept;	    /* The next accept() */
static int fail_connect[3]; /* If not 0, the errors of the next calls of connect(), in this order */
static int full_until_send; /* So many calls to send() and sendto() find no buffer. Negative: all of them */
static int keep_alive;	    /* Atomic. How many connections have it */
static int no_delay;	    /* The same for TCP_NODELAY */

int __real_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **result);
int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg);
int __real_socket(int domain, int type, int protocol);

/* Not every system has the number of an interface in the text of an address, so it is added here */

static struct addrinfo **add_address(struct addrinfo **next, const char *host, const char *port)
{
	const struct addrinfo hints = {.ai_socktype = SOCK_STREAM, .ai_flags = AI_NUMERICHOST};
	char address[64];
	char *scope;

	snprintf(address, sizeof(address), "%s", host);
	scope = strchr(address, '%');

	if (scope) {
		*scope++ = '\0';
	}

	if (__real_getaddrinfo(address, port, &hints, next)) {
		abort();
	}

	if (scope) {
		((struct sockaddr_in6 *)(*next)->ai_addr)->sin6_scope_id = strtoul(scope, NULL, 10);
	}

	return &(*next)->ai_next;
}

static struct addrinfo *make_addresses(int count, const char *other, const char *port)
{
	struct addrinfo *first = NULL, **next = &first;

	for (int i = 1; i <= count; i++) {
		char host[16];

		snprintf(host, sizeof(host), "127.0.0.%d", different_addresses ? i : 1);
		next = add_address(next, host, port);
	}

	if (other) {
		add_address(next, other, port);
	}

	return first;
}

int __wrap_getaddrinfo(const char *host, const char *port, const struct addrinfo *hints, struct addrinfo **result)
{
	if (hints->ai_flags & AI_NUMERICHOST) {
		/* These allocations are not the ones of the driver */

		fail_alloc_pause(true);

		const int rc = __real_getaddrinfo(host, port, hints, result);

		fail_alloc_pause(false);

		return rc;
	}

	pthread_mutex_lock(&gate_lock);
	waiting++;
	most = waiting > most ? waiting : most;
	pthread_cond_broadcast(&gate_changed);

	while (gate_closed && (!gate_name || !strcmp(gate_name, host))) {
		pthread_cond_wait(&gate_changed, &gate_lock);
	}

	const struct answer now = answer;
	const char *other = strcmp(host, "name-other") ? NULL : other_address;

	waiting--;
	finished++;
	pthread_cond_broadcast(&gate_changed);
	pthread_mutex_unlock(&gate_lock);

	/* The mount must still exist. Unity is only for the thread of the test. */

	if (strncmp(host, "name", 4)) {
		abort();
	}

	if (now.error) {
		return now.error;
	}

	fail_alloc_pause(true);
	*result = make_addresses(now.addresses, other, port);
	fail_alloc_pause(false);

	return 0;
}

struct thread {
	void *(*function)(void *);
	void *arg;
};

/* In the order of their start. Not from malloc(), because the tests count its calls. */
static struct thread thread_list[256];

static void *run_thread(void *arg)
{
	const struct thread *thread = arg;
	const int fail_alloc = __atomic_load_n(&fail_alloc_in_thread, __ATOMIC_SEQ_CST);

	if (fail_alloc) {
		fail_alloc_start(fail_alloc);
	}

	void *result = thread->function(thread->arg);

	pthread_mutex_lock(&gate_lock);
	ended++;
	pthread_cond_broadcast(&gate_changed);
	pthread_mutex_unlock(&gate_lock);

	return result;
}

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg)
{
	if (fail_thread) {
		return EAGAIN;
	}

	pthread_mutex_lock(&gate_lock);

	if (started == sizeof(thread_list) / sizeof(thread_list[0])) {
		abort();
	}

	struct thread *next = &thread_list[started];

	*next = (struct thread){function, arg};

	const int rc = __real_pthread_create(thread, attr, run_thread, next);

	started += !rc;
	pthread_mutex_unlock(&gate_lock);

	return rc;
}

int __wrap_socket(int domain, int type, int protocol)
{
	/* Later is too late: another thread could start a program. The gate is only for the driver, not for the test.
	 */

#ifdef SOCK_CLOEXEC
	if (!(type & SOCK_NONBLOCK) || !(type & SOCK_CLOEXEC)) {
		abort();
	}
#endif

	if (fail_sockets) {
		fail_sockets--;
		errno = EMFILE;
		return -1;
	}

	if (domain == AF_INET6 && fail_ip6) {
		errno = fail_ip6;
		return -1;
	}

	return __real_socket(domain, type, protocol);
}

int __real_setsockopt(int fd, int level, int name, const void *value, socklen_t len);
int __real_bind(int fd, const struct sockaddr *address, socklen_t len);
int __real_accept4(int fd, struct sockaddr *address, socklen_t *len, int flags);
int __real_accept(int fd, struct sockaddr *address, socklen_t *len);
int __real_connect(int fd, const struct sockaddr *address, socklen_t len);
ssize_t __real_send(int fd, const void *buffer, size_t size, int flags);
ssize_t __real_sendto(int fd, const void *buffer, size_t size, int flags, const struct sockaddr *address,
		      socklen_t len);

int __wrap_setsockopt(int fd, int level, int name, const void *value, socklen_t len)
{
	if (level == IPPROTO_IPV6 && name == IPV6_V6ONLY && !*(const int *)value && fail_both) {
		errno = ENOPROTOOPT;
		return -1;
	}

	if (level == SOL_SOCKET && name == SO_BINDTODEVICE && fail_interface) {
		errno = fail_interface;
		return -1;
	}

	if (level == SOL_SOCKET && name == SO_KEEPALIVE) {
		__atomic_add_fetch(&keep_alive, 1, __ATOMIC_SEQ_CST);
	}

	if (level == IPPROTO_TCP && name == TCP_NODELAY && *(const int *)value) {
		__atomic_add_fetch(&no_delay, 1, __ATOMIC_SEQ_CST);
	}

	return __real_setsockopt(fd, level, name, value, len);
}

int __wrap_bind(int fd, const struct sockaddr *address, socklen_t len)
{
	if (address->sa_family == AF_INET6 && fail_bind_ip6) {
		errno = EADDRNOTAVAIL;
		return -1;
	}

	return __real_bind(fd, address, len);
}

int __wrap_connect(int fd, const struct sockaddr *address, socklen_t len)
{
	const int error = fail_connect[0];

	if (error) {
		fail_connect[0] = fail_connect[1];
		fail_connect[1] = fail_connect[2];
		fail_connect[2] = 0;
		errno = error;
		return -1;
	}

	return __real_connect(fd, address, len);
}

static bool is_full(void)
{
	if (full_until_send > 0) {
		full_until_send--;
	} else if (!full_until_send) {
		return false;
	}

	errno = ENOBUFS;

	return true;
}

ssize_t __wrap_send(int fd, const void *buffer, size_t size, int flags)
{
	return is_full() ? -1 : __real_send(fd, buffer, size, flags);
}

ssize_t __wrap_sendto(int fd, const void *buffer, size_t size, int flags, const struct sockaddr *address, socklen_t len)
{
	return is_full() ? -1 : __real_sendto(fd, buffer, size, flags, address, len);
}

static bool accept_fails(void)
{
	if (!fail_accept) {
		return false;
	}

	errno = fail_accept;
	fail_accept = 0;

	return true;
}

#ifdef SOCK_CLOEXEC
int __wrap_accept4(int fd, struct sockaddr *address, socklen_t *len, int flags)
{
#ifdef OCRE_TEST_BOARD_DIRECTORY
	/* There, the accept() of the test also comes here */

	if (!flags) {
		return __real_accept4(fd, address, len, flags);
	}
#endif

	if (!(flags & SOCK_NONBLOCK) || !(flags & SOCK_CLOEXEC)) {
		abort();
	}

	return accept_fails() ? -1 : __real_accept4(fd, address, len, flags);
}

int __wrap_accept(int fd, struct sockaddr *address, socklen_t *len)
{
	/* Only the test uses it */

	return __real_accept(fd, address, len);
}
#else
/* The driver and the test use the same function. Only the driver expects that it fails. */
int __wrap_accept(int fd, struct sockaddr *address, socklen_t *len)
{
	return accept_fails() ? -1 : __real_accept(fd, address, len);
}
#endif

static void set_gate(bool closed)
{
	pthread_mutex_lock(&gate_lock);
	gate_closed = closed;
	pthread_cond_broadcast(&gate_changed);
	pthread_mutex_unlock(&gate_lock);
}

/* Returns an error after 30 seconds */
static int wait_for_number(const int *number, int value)
{
	int rc = 0;
	struct timespec end;

	clock_gettime(CLOCK_REALTIME, &end);
	end.tv_sec += 30;
	pthread_mutex_lock(&gate_lock);

	while (*number != value && !rc) {
		rc = pthread_cond_timedwait(&gate_changed, &gate_lock, &end);
	}

	pthread_mutex_unlock(&gate_lock);

	return rc;
}

static void wait_until(const int *number, int value)
{
	TEST_ASSERT_EQUAL_INT(0, wait_for_number(number, value));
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
	/* After a test that failed, the first check in tearDown() has ended it */

	mounted_destroy();
	set_answer(1, 0);
	pthread_mutex_lock(&gate_lock);
	waiting = most = finished = started = ended = 0;
	pthread_mutex_unlock(&gate_lock);
	fds_before = count_open_fds();
}

void tearDown(void)
{
	fail_alloc_stop();
	fail_thread = fail_sockets = full_until_send = 0;
	memset(fail_connect, 0, sizeof(fail_connect));
	fail_ip6 = fail_both = fail_bind_ip6 = fail_interface = fail_accept = 0;
	__atomic_store_n(&fail_alloc_in_thread, 0, __ATOMIC_SEQ_CST);
	set_gate(false);
	gate_name = NULL;

	/* After a test that failed, an assertion ends this function. So they are at the end. */

	const int rc_waiting = wait_for_number(&waiting, 0);

	mounted_destroy();

	/* All of them, or they could disturb the next test, and the sanitizer could see their memory as lost */

	const int rc_ended = wait_for_number(&ended, started);

	/* The thread that watches the sockets closes its event a moment later */

	for (int i = 0; i < 500 && count_open_fds() != fds_before; i++) {
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_INT(0, rc_waiting);
	TEST_ASSERT_EQUAL_INT(0, rc_ended);
	TEST_ASSERT_EQUAL_INT(fds_before, count_open_fds());
}

#ifdef __ZEPHYR__
/* These are in the tables with the differences of the systems, in docs/using/vfs/drivers */

#define WRITE_AFTER_RESET   (-ENOTCONN)
#define NOT_OUR_ADDRESS	    (-ENOENT)
#define NOT_CONNECTED_LOCAL "0.0.0.0" /* It only knows the address when there is a connection */
#define NOT_CONNECTED_IPV6  "[::]"
#define LARGEST_SCOPE	    "255"
#else
#define WRITE_AFTER_RESET   (-EPIPE)
#define NOT_OUR_ADDRESS	    (-EADDRNOTAVAIL)
#define NOT_CONNECTED_LOCAL "127.0.0.1"
#define NOT_CONNECTED_IPV6  "[::1]"
#define LARGEST_SCOPE	    "4294967295"
#endif

union test_address {
	struct sockaddr any;
	struct sockaddr_in ip4;
	struct sockaddr_in6 ip6;
};

/* 127.0.0.1 or ::1. Returns the size. */
static socklen_t fill_address(union test_address *address, int family, int port)
{
	memset(address, 0, sizeof(*address));

	if (family == AF_INET) {
		address->ip4.sin_family = AF_INET;
		address->ip4.sin_port = htons(port);
		address->ip4.sin_addr.s_addr = htonl(0x7f000001);
		return sizeof(address->ip4);
	}

	address->ip6.sin6_family = AF_INET6;
	address->ip6.sin6_port = htons(port);
	address->ip6.sin6_addr.s6_addr[15] = 1;

	return sizeof(address->ip6);
}

/* Returns negative if somebody has this port */

static int bind_to(int family, int port)
{
	union test_address address;
	const socklen_t len = fill_address(&address, family, port);
	int fd = __real_socket(family, SOCK_STREAM, 0);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	if (bind(fd, &address.any, len)) {
		const int error = errno;

		close(fd);
		errno = error;
		return -1;
	}

	return fd;
}

/* Listens on 127.0.0.1 or ::1, with a new port if it is 0 */

static int listen_on(int family, int *port)
{
	union test_address address;
	socklen_t len = sizeof(address);
	int fd = bind_to(family, *port);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, listen(fd, 8));
	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, &address.any, &len));
	*port = ntohs(family == AF_INET ? address.ip4.sin_port : address.ip6.sin6_port);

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
		"tcp_client,dst=name",
		"tcp_client,port=80",
		"tcp_client,dst,port=80",
		"tcp_client,dst=,port=80",
		"tcp_client,dst=[],port=80",
		"tcp_client,dst=[::1,port=80",
		"tcp_client,dst=[,port=80",
		"tcp_client,dst=name,port",
		"tcp_client,dst=name,port=0",
		"tcp_client,dst=name,port=65536",
		"tcp_client,dst=name,port=http",
		"tcp_client,dst=name,port=80,interface",
		"tcp_client,dst=name,port=80,interface=",
		"tcp_client,dst=name,port=80,server",
		"tcp_client",
		"tcp_client,interface=lo",
		"tcp_server",
		"tcp_server,port",
		"tcp_server,port=0",
		"tcp_server,port=65536",
		"tcp_server,port=80,dst=name",
		"tcp_server,port=80,interface=",
		"net,port=80",
		"net,interface=",
		"net,tcp",
		"net,connect=example.com",
		"net,udp=53",
		"net,listen=0",
		"net,listen=65536",
		"net,listen=http",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}

	for (int i = 1; i <= 2; i++) {
		/* After the virtual files, the text, the options, the path and the list of mounts */

		fail_alloc_start(5 + i);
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
		usleep(1000);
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
	int listener = listen_on(AF_INET, &port);
	char device[64];

	/* A number does not need a thread. Zeros in front of the port are also valid. */

	fail_thread = 1;
	snprintf(device, sizeof(device), "tcp_client,dst=127.0.0.1,port=00%d", port);
	TEST_ASSERT_TRUE(mounted_create(device));

	const int before = __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST);
	const int before_no_delay = __atomic_load_n(&no_delay, __ATOMIC_SEQ_CST);
	struct ocre_vfs_file *file = open_client(true);

	fail_thread = 0;
	check_echo(file, listener);

	/* A server that disappears is noticed */

	TEST_ASSERT_EQUAL_INT(before + 1, __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST));
	TEST_ASSERT_EQUAL_INT(before_no_delay + 1, __atomic_load_n(&no_delay, __ATOMIC_SEQ_CST));
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_SOCKET_STREAM, st.type);

	/* There is no directory for it, so it has no number */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_SOCKET_STREAM, st.type);
	TEST_ASSERT_EQUAL_UINT64(0, st.id);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));
	ocre_vfs_close(file);
	close(listener);
}

static void test_name(void)
{
	int port = 0;
	int listener = listen_on(AF_INET, &port);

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
	int listener = listen_on(AF_INET6, &port);

	set_answer(1, 0);
	other_address = "::1";
	mount_client("name-other", port);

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
		{EAI_NODATA, -EHOSTUNREACH},
		/* This one must not look like -EAGAIN, which means to wait */
		{EAI_AGAIN, -EHOSTUNREACH},
		{EAI_MEMORY, -ENOMEM},
		{EAI_FAIL, -EHOSTUNREACH},
	};
	int port = 0;
	char byte;

	close(listen_on(AF_INET, &port));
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
			usleep(1000);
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

	/* But not if the last address could not even be tried. Nothing else hides an error. EAGAIN would mean to wait.
	 */

	static const struct {
		int errors[3], expected;
	} several[] = {
		{{ECONNREFUSED, ENETUNREACH}, -ECONNREFUSED},
		{{ECONNREFUSED, EAFNOSUPPORT, EADDRNOTAVAIL}, -ECONNREFUSED},
		{{ENETUNREACH, ECONNREFUSED}, -ECONNREFUSED},
		{{ENETUNREACH, ECONNREFUSED, ENETUNREACH}, -ECONNREFUSED},
		{{ETIMEDOUT, ECONNREFUSED}, -ECONNREFUSED},
		{{ENETUNREACH}, -ENETUNREACH},
		{{EAGAIN}, -EADDRNOTAVAIL},
		{{ETIMEDOUT, EAGAIN}, -ETIMEDOUT},
	};

	for (size_t i = 0; i < sizeof(several) / sizeof(several[0]); i++) {
		int count = 0;

		while (count < 3 && several[i].errors[count]) {
			count++;
		}

		memcpy(fail_connect, several[i].errors, sizeof(fail_connect));
		set_answer(count, 0);
		TEST_ASSERT_EQUAL_INT(several[i].expected, open_waiting(NULL));
		TEST_ASSERT_EQUAL_INT(0, fail_connect[0]);
	}

	/* The same if the real connection has failed first: 127.0.0.1 refuses it, and then there is no second socket */

	int fd = bind_to(AF_INET, 0);
	struct sockaddr_in address;
	socklen_t len = sizeof(address);

	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, (struct sockaddr *)&address, &len));
	mounted_destroy();
	mount_client("name-other", ntohs(address.sin_port));
	other_address = "::1";
	fail_ip6 = EAFNOSUPPORT;
	set_answer(1, 0);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, open_waiting(NULL));
	close(fd);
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

#ifdef __ZEPHYR__
/* Only the direction to the container can be ended. The connection still works after the others. */
static void test_shutdown(void)
{
	int port = 0;
	int listener = listen_on(AF_INET, &port);
	char byte;

	mount_client("127.0.0.1", port);

	struct ocre_vfs_file *file = open_client(false);
	int client = accept(listener, NULL, NULL);

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_shutdown(file, 0));
	TEST_ASSERT_EQUAL_INT(-ENOTSUP, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(-ENOTSUP, ocre_vfs_shutdown(file, OCRE_VFS_READ | OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "x"));
	TEST_ASSERT_EQUAL_INT(1, recv(client, &byte, 1, 0));
	TEST_ASSERT_EQUAL_INT(1, send(client, "x", 1, 0));
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_READ));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	ocre_vfs_close(file);
	close(client);
	close(listener);
}
#else
static void test_shutdown(void)
{
	int port = 0;
	int listener = listen_on(AF_INET, &port);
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

	/* It is connected as soon as accept() returns, also if the container has not looked yet */

	file = open_client(true);
	client = accept(listener, NULL, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(0, recv(client, &byte, 1, 0));
	ocre_vfs_close(file);
	close(client);
	close(listener);
}

#endif

/* The other side ends the connection with an error */

static void test_reset(void)
{
	const struct linger linger = {.l_onoff = 1};
	int64_t timeout;
	int port = 0;
	int listener = listen_on(AF_INET, &port);

	mount_client("127.0.0.1", port);

	struct ocre_vfs_file *file = open_client(false);
	int client = accept(listener, NULL, NULL);
	char byte;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	setsockopt(client, SOL_SOCKET, SO_LINGER, &linger, sizeof(linger));
	close(client);

	while (!(ocre_vfs_poll(file, &timeout) & OCRE_VFS_HANGUP)) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(-ECONNRESET, ocre_vfs_read(file, &byte, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(WRITE_AFTER_RESET, mounted_write(file, "x"));
	ocre_vfs_close(file);
	close(listener);
}

/* Whoever has the connection when the thread finishes frees it. The sanitizer checks this. */

static void test_close_while_resolving(void)
{
	mount_client("name", 1);
	set_gate(true);

	struct ocre_vfs_file *file = open_client(true);

	wait_until(&waiting, 1);
	ocre_vfs_close(file);
	set_gate(false);

	/* And while a thread waits in open(). First, the other one has to end, or it would give its answer to this one.
	 */

	struct worker worker;

	wait_until(&ended, 1);
	set_gate(true);
	worker_start(&worker, open_waiting, NULL);
	wait_until(&waiting, 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_interrupt(mounted_vfs);
	TEST_ASSERT_EQUAL_INT(-EINTR, worker_join(&worker));
}

/* The thread cannot be interrupted, so there is only one for each name, whatever the container does */

static void test_same_name(void)
{
	struct ocre_vfs_file *files[4];
	int64_t timeout;
	int port = 0;
	int listener = listen_on(AF_INET, &port);

	mount_client("name", port);
	set_gate(true);

	/* It goes on for the files that are closed, and the next ones get its answer */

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
			usleep(1000);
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
			usleep(1000);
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

		struct ocre_vfs_file *file = open_client(true);

		wait_until(&waiting, i);
		ocre_vfs_close(file);
		ocre_vfs_close(open_client(true));
		mounted_destroy();
	}

	set_gate(false);
	wait_until(&ended, 2);
}

static void check_type(const char *path, enum ocre_vfs_type type)
{
	struct ocre_vfs_stat st;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, mounted_stat(path, &st), path);
	TEST_ASSERT_EQUAL_INT_MESSAGE(type, st.type, path);
}

static int open_path(const char *path, bool nonblock, struct ocre_vfs_file **file)
{
	return mounted_open_path(path, OCRE_VFS_READ | OCRE_VFS_WRITE, nonblock, file);
}

/* The path is PREFIX, and then the address of a server */

static void check_paths(const char *prefix)
{
	static const char *const valid[] = {
		"name:80",  "name:1",	       "name:65535",   "name:0080",
		"[::1]:80", "[fe80::1%lo]:80", "127.0.0.1:80", "a-very-long.name.example.com:443",
	};
	static const char *const invalid[] = {
		"name",	    "name:",	"name:0",    "name:65536", "name:99999999999", "name:http", "name:8 0",
		"name:+80", "name:-80", ":80",	     ":",	   "::1:80",	       "[::1]",	    "[]:80",
		"[::1:80",  "::1]:80",	"name/x:80", "name:80/x",  "name:80:",	       "a:b:80",    "name:0x50",
	};
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;
	char path[64];

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		snprintf(path, sizeof(path), "%s%s", prefix, valid[i]);
		check_type(path, OCRE_VFS_SOCKET_STREAM);
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(path, sizeof(path), "%s%s", prefix, invalid[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, mounted_stat(path, &st), path);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, open_path(path, false, &file), path);
	}
}

/* The container chooses the server */

static void test_any_server(void)
{
	struct ocre_vfs_file *file;
	char name[16], path[64];
	int port = 0;
	int listener = listen_on(AF_INET, &port);

	TEST_ASSERT_TRUE(mounted_create("net,connect"));
	check_type("tcp", OCRE_VFS_DIRECTORY);
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("tcp", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_readdir("tcp/name:80", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("tcp/x", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-EISDIR, open_path("tcp", false, &file));
	check_paths("tcp/");

	static const char *const hosts[] = {"127.0.0.1", "name"};

	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof(path), "tcp/%s:%d", hosts[i], port);
		TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &file));
		check_echo(file, listener);
		TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(file, true, NULL, &(struct ocre_vfs_file *){NULL}));
		ocre_vfs_close(file);
	}

	/* After the two of the core, the connection and the server */

	for (int i = 3; i <= 4; i++) {
		fail_alloc_start(i);
		TEST_ASSERT_EQUAL_INT(-ENOMEM, open_path(path, false, &file));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}

	close(listener);
}

/* Some names at the same time, but not more than the limit. The others wait. */

static void test_several_names(void)
{
	enum {
		COUNT = CONFIG_OCRE_VFS_NET_LOOKUPS + 3
	};
	struct ocre_vfs_file *files[COUNT];
	struct ocre_vfs_file *again[2];
	int64_t timeout;
	char path[32];
	int port = 0;
	int listener = listen_on(AF_INET, &port);

	TEST_ASSERT_TRUE(mounted_create("net"));
	set_gate(true);

	for (int i = 0; i < COUNT; i++) {
		snprintf(path, sizeof(path), "tcp/name%d:%d", i, port);
		TEST_ASSERT_EQUAL_INT(0, open_path(path, true, &files[i]));
	}

	/* The first and the last one again */

	TEST_ASSERT_EQUAL_INT(0, open_path(path, true, &again[1]));
	snprintf(path, sizeof(path), "tcp/name0:%d", port);
	TEST_ASSERT_EQUAL_INT(0, open_path(path, true, &again[0]));
	wait_until(&waiting, CONFIG_OCRE_VFS_NET_LOOKUPS);

	/* One file of a name that is looked up now, and all the files of one that waits. Nobody asks for this one. */

	ocre_vfs_close(files[0]);
	ocre_vfs_close(files[COUNT - 1]);
	ocre_vfs_close(again[1]);
	files[0] = again[0];
	set_gate(false);

	for (int i = 0; i < COUNT - 1; i++) {
		while (!ocre_vfs_poll(files[i], &timeout)) {
			usleep(1000);
		}

		TEST_ASSERT_EQUAL_INT(1, mounted_write(files[i], "x"));
		ocre_vfs_close(files[i]);
	}

	TEST_ASSERT_EQUAL_INT(CONFIG_OCRE_VFS_NET_LOOKUPS, most);
	TEST_ASSERT_EQUAL_INT(COUNT - 1, finished);
	close(listener);
}

static struct ocre_vfs_file *path_file(const char *path, int flags, bool nonblock)
{
	struct ocre_vfs_file *file = NULL;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, mounted_open_path(path, flags, nonblock, &file), path);

	return file;
}

/* Everything that a file has */

static void read_all(const char *path, char *text, size_t size)
{
	struct ocre_vfs_file *file = path_file(path, OCRE_VFS_READ, false);
	size_t len = 0;

	/* In small parts, as some programs do. Each one waits, but there is nothing to wait for. */

	for (ssize_t part = 1; part > 0; len += part) {
		int64_t timeout;

		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(file, &timeout));
		part = ocre_vfs_read(file, text + len, size - 1 - len < 7 ? size - 1 - len : 7, 0, false, NULL);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, part);
	}

	text[len] = '\0';
	ocre_vfs_close(file);
}

static void expect_all(const char *path, const char *expected)
{
	char text[1024];

	read_all(path, text, sizeof(text));
	TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, text, path);
}

/* A name that nobody answers does not stop the others */

static void test_slow_name(void)
{
	TEST_ASSERT_TRUE(mounted_create("net"));
	gate_name = "name-slow";
	set_gate(true);

	struct ocre_vfs_file *slow = path_file("dns/name-slow", OCRE_VFS_READ, true);

	wait_until(&waiting, 1);
	expect_all("dns/name", "127.0.0.1\n");
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(slow, &(char){0}, 1, 0, true, NULL));
	ocre_vfs_close(slow);
}

static void test_dns(void)
{
	static const char *const invalid[] = {"dns/", "dns/a/b", "dns/::1", "dns/name:80", "dns/[]", "dns/[::1"};
	struct ocre_vfs_file *file, *other;
	struct ocre_vfs_stat st;
	int64_t timeout;
	char expected[1024] = "", text[1024];

	TEST_ASSERT_TRUE(mounted_create("net"));
	check_type("dns", OCRE_VFS_DIRECTORY);
	check_type("dns/name", OCRE_VFS_CHARACTER_DEVICE);
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("dns", 0, text, sizeof(text)));

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, mounted_stat(invalid[i], &st), invalid[i]);
	}

	/* Not more than 16 addresses */

	different_addresses = true;
	set_answer(24, 0);

	for (int i = 1; i <= 16; i++) {
		snprintf(expected + strlen(expected), sizeof(expected) - strlen(expected), "127.0.0.%d\n", i);
	}

	expect_all("dns/name", expected);
	different_addresses = false;

	/* The form of the addresses for IPv6 is the one for a path. The longest one also fits. */

	set_answer(1, 0);
	other_address = "::1";
	expect_all("dns/name-other", "127.0.0.1\n[::1]\n");
	other_address = "::ffff:192.0.2.1";
	expect_all("dns/name-other", "127.0.0.1\n192.0.2.1\n");
	set_answer(0, 0);
	other_address = "fe80:1111:2222:3333:4444:5555:6666:7777%" LARGEST_SCOPE;
	expect_all("dns/name-other", "[fe80:1111:2222:3333:4444:5555:6666:7777%" LARGEST_SCOPE "]\n");

	/* A number needs no question */

	fail_thread = 1;
	expect_all("dns/127.0.0.1", "127.0.0.1\n");
	expect_all("dns/[::1]", "[::1]\n");
#ifdef __linux__
	/* On the boards, getaddrinfo() does not know the number of an interface */

	expect_all("dns/[fe80::1%7]", "[fe80::1%7]\n");
#endif
	fail_thread = 0;

	/* It can only be read, and it is not a socket */

	TEST_ASSERT_EQUAL_INT(-EACCES, open_path("dns/127.0.0.1", false, &file));
	TEST_ASSERT_EQUAL_INT(-EACCES, mounted_open_path("dns/127.0.0.1", OCRE_VFS_WRITE, false, &file));
	file = path_file("dns/127.0.0.1", OCRE_VFS_READ, false);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st.type);
	TEST_ASSERT_EQUAL_UINT64(0, st.id);
	TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_shutdown(file, OCRE_VFS_READ));
	TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_accept(file, true, NULL, &other));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("sockets", 0, text, sizeof(text)));
	ocre_vfs_close(file);

	/* Unknown names are different from no answer, only here */

	static const struct {
		int error, expected;
	} errors[] = {
		{EAI_NONAME, -ENOENT},	    {EAI_NODATA, -ENOENT},     {0, -ENOENT},
		{EAI_AGAIN, -EHOSTUNREACH}, {EAI_FAIL, -EHOSTUNREACH}, {EAI_MEMORY, -ENOMEM},
	};

	for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
		set_answer(0, errors[i].error);
		TEST_ASSERT_EQUAL_INT(errors[i].expected, mounted_open_path("dns/name", OCRE_VFS_READ, false, &file));

		/* Without waiting, the answer comes later */

		set_gate(true);
		file = path_file("dns/name", OCRE_VFS_READ, true);
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, text, 1, 0, true, NULL));
		set_gate(false);

		while (!ocre_vfs_poll(file, &timeout)) {
			usleep(1000);
		}

		TEST_ASSERT_EQUAL_INT(errors[i].expected, ocre_vfs_read(file, text, 1, 0, true, NULL));
		ocre_vfs_close(file);
	}

	/* No memory for the text, after the two of the core, the connection, the name, and the addresses */

	fail_alloc_start(6);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open_path("dns/127.0.0.1", OCRE_VFS_READ, false, &file));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

/* A port that is free. Until the test uses it, the system must not give it to another program. So it is not one of
 * those that the system chooses, which begin at 32768 on Linux.
 */

static int find_port(void)
{
	int fd;
	int port = 0;

	close(listen_on(AF_INET, &port));
	port = 20000 + port % 10000;

	while ((fd = bind_to(AF_INET, port)) < 0) {
		TEST_ASSERT_LESS_THAN_INT(32768, ++port);
	}

	close(fd);

	return port;
}

static int connect_to(int family, int port)
{
	union test_address address;
	const socklen_t len = fill_address(&address, family, port);
	int fd = __real_socket(family, SOCK_STREAM, 0);

	if (fd >= 0 && connect(fd, &address.any, len)) {
		close(fd);
		return -1;
	}

	return fd;
}

static struct ocre_vfs_file *accept_client(struct ocre_vfs_file *server)
{
	struct ocre_vfs_file *client;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_accept(server, false, NULL, &client));

	return client;
}

static void mount_server(int port, const char *options)
{
	char device[64];

	snprintf(device, sizeof(device), "tcp_server,port=%d%s", port, options);
	TEST_ASSERT_TRUE(mounted_create(device));
}

static void check_server(struct ocre_vfs_file *server, int family, int port)
{
	struct ocre_vfs_file *client;
	int64_t timeout = OCRE_VFS_FOREVER;
	char buffer[8] = "";

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_accept(server, true, NULL, &client));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(server, &timeout));

	const int before = __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST);
	int fd = connect_to(family, port);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	while (!ocre_vfs_poll(server, &timeout)) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(server, &timeout));

	/* The first one has ended the connection before accept(). Then it waits for the next one. */

	fail_accept = ECONNABORTED;
	client = accept_client(server);
	TEST_ASSERT_EQUAL_INT(before + 1, __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(client, true, NULL, &(struct ocre_vfs_file *){NULL}));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(client, buffer, sizeof(buffer), 0, true, NULL));
	TEST_ASSERT_EQUAL_INT(4, send(fd, "ping", 4, 0));
	TEST_ASSERT_EQUAL_INT(4, ocre_vfs_read(client, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_STRING("ping", buffer);
	TEST_ASSERT_EQUAL_INT(4, mounted_write(client, "pong"));
	TEST_ASSERT_EQUAL_INT(4, recv(fd, buffer, sizeof(buffer), 0));

	/* The server ends the connection first, so the system keeps its port for some time */

	ocre_vfs_close(client);
	TEST_ASSERT_EQUAL_INT(0, recv(fd, buffer, sizeof(buffer), 0));
	close(fd);
}

static void test_server(void)
{
	const int port = find_port();
	struct ocre_vfs_file *other;
	char byte;

	mount_server(port, "");
	check_type("", OCRE_VFS_SOCKET_STREAM);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &(struct ocre_vfs_stat){0}));

	/* It only listens while the file is open, and it can be opened again at once */

	for (int i = 0; i < 3; i++) {
		struct ocre_vfs_file *server = mounted_file(OCRE_VFS_READ, false);

		TEST_ASSERT_EQUAL_INT(-EADDRINUSE, mounted_open(OCRE_VFS_READ, false, &other));
		TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_read(server, &byte, 1, 0, false, NULL));
		TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(server, OCRE_VFS_WRITE));
		check_server(server, AF_INET, port);

		if (TCP_HAS_BOTH) {
			check_server(server, AF_INET6, port);
		}

		ocre_vfs_close(server);
		TEST_ASSERT_EQUAL_INT(-1, connect_to(AF_INET, port));
	}

	struct ocre_vfs_file *server = mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	TEST_ASSERT_EQUAL_INT(-ENOTCONN, mounted_write(server, "x"));

	/* A client is not lost if there is no memory for it. After the two of the core. */

	int fd = connect_to(AF_INET, port);

	fail_alloc_start(3);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, ocre_vfs_accept(server, false, NULL, &other));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	fail_accept = EMFILE;
	TEST_ASSERT_EQUAL_INT(-EMFILE, ocre_vfs_accept(server, false, NULL, &other));
	other = accept_client(server);

	/* The connection does not need the server */

	ocre_vfs_close(server);
	TEST_ASSERT_EQUAL_INT(1, mounted_write(other, "x"));
	TEST_ASSERT_EQUAL_INT(1, recv(fd, &byte, 1, 0));
	ocre_vfs_close(other);
	close(fd);
}

static int accept_waiting(void *arg)
{
	struct ocre_vfs_file *client;
	const int rc = ocre_vfs_accept(arg, false, NULL, &client);

	if (!rc) {
		ocre_vfs_close(client);
	}

	return rc;
}

static void test_end_accept(void)
{
	const int port = find_port();
	struct worker worker;

	mount_server(port, "");

	struct ocre_vfs_file *server = mounted_file(OCRE_VFS_READ, false);

	/* A client wakes it up */

	worker_start(&worker, accept_waiting, server);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	const int64_t start = ocre_vfs_now();
	int fd = connect_to(AF_INET, port);

	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_LESS_THAN_INT(800, (int)((ocre_vfs_now() - start) / 1000000));
	close(fd);

	worker_start(&worker, accept_waiting, server);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_interrupt(mounted_vfs);
	TEST_ASSERT_EQUAL_INT(-EINTR, worker_join(&worker));
	ocre_vfs_close(server);
}

/* Not every system has IPv6, or one socket for both */

static void test_only_ip4(void)
{
	const int port = find_port();
	struct ocre_vfs_file *server;

	mount_server(port, "");

	for (int i = 0; i < 3; i++) {
		fail_ip6 = i == 0 ? EAFNOSUPPORT : 0;
		fail_both = i == 1;
		fail_bind_ip6 = i == 2;
		server = mounted_file(OCRE_VFS_READ, false);
		check_server(server, AF_INET, port);
		TEST_ASSERT_EQUAL_INT(-1, connect_to(AF_INET6, port));
		ocre_vfs_close(server);
	}

	/* This is another problem, so the other family would not help */

	fail_bind_ip6 = 0;
	fail_sockets = 1;
	TEST_ASSERT_EQUAL_INT(-EMFILE, mounted_open(OCRE_VFS_READ, false, &server));
	TEST_ASSERT_EQUAL_INT(0, fail_sockets);
}

static uint64_t get_id(struct ocre_vfs_file *file)
{
	struct ocre_vfs_stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_SOCKET_STREAM || st.type == OCRE_VFS_SOCKET_DGRAM);

	return st.id;
}

/* What is in the file of a socket */

static void get_info(struct ocre_vfs_file *file, char text[256])
{
	char path[40];

	snprintf(path, sizeof(path), "sockets/%llu", (unsigned long long)get_id(file));
	read_all(path, text, 256);
}

static void expect_info(struct ocre_vfs_file *file, const char *state, const char *local, const char *remote)
{
	char text[256], expected[256];

	get_info(file, text);
	snprintf(expected, sizeof(expected), "state %s\nlocal %s\nremote %s\n", state, local, remote);
	TEST_ASSERT_EQUAL_STRING(expected, text);
}

/* The own port of a file, as a container finds it */

static int get_port(struct ocre_vfs_file *file)
{
	char text[256];

	get_info(file, text);

	char *line = strstr(text, "local ");

	TEST_ASSERT_NOT_NULL(line);
	*strchr(line, '\n') = '\0';

	return atoi(strrchr(line, ':') + 1);
}

static void test_net(void)
{
	static const char *const names[] = {"tcp", "tcp-listen", "udp", "udp-listen", "dns", "sockets"};
	const int port = find_port();
	struct ocre_vfs_file *server, *client, *accepted;
	struct ocre_vfs_stat st;
	char path[64], name[16];

	TEST_ASSERT_TRUE(mounted_create("net"));
	check_type("", OCRE_VFS_DIRECTORY);
	TEST_ASSERT_EQUAL_INT(-EISDIR, open_path("", false, &server));

	for (int i = 0; i < 6; i++) {
		check_type(names[i], OCRE_VFS_DIRECTORY);
		TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", i, name, sizeof(name)));
		TEST_ASSERT_EQUAL_STRING(names[i], name);
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir(names[i], 0, name, sizeof(name)));
	}

	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("", 6, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, mounted_readdir("", 1, name, 10));
	TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", 1, name, 11));

	static const char *const invalid[] = {
		"tcp2",
		"tcpx/name:80",
		"tc/name:80",
		"listen",
		"listen/80",
		"tcp-listen/",
		"tcp-listen/x",
		"tcp-listen/1/2",
		"tcp-listen/65536",
		"tcp-listen/name:80",
		"tcp-listen/:80",
		"tcp-listen/::1:0",
		"tcp-listen/[::1%]:0",
		"tcp-listen/-1",
		"udp-listen/name:80",
		"udp-listen/1.2:x",
		"udp-listen/+1",
		"name:80",
		"sockets/1",
		"sockets/x",
		"sockets/",
		"sockets/0",
		"sockets/-1",
		"sockets/1/2",
		"sockets/18446744073709551617",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, mounted_stat(invalid[i], &st), invalid[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, open_path(invalid[i], false, &server), invalid[i]);
	}

	snprintf(path, sizeof(path), "tcp-listen/%d", port);
	check_type(path, OCRE_VFS_SOCKET_STREAM);
	TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &server));
	TEST_ASSERT_EQUAL_INT(-EADDRINUSE, open_path(path, false, &client));
	check_server(server, AF_INET, port);

	/* Both sides in the same container */

	snprintf(path, sizeof(path), "tcp/127.0.0.1:%d", port);
	TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &client));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(client, true, NULL, &accepted));
	accepted = accept_client(server);
	TEST_ASSERT_EQUAL_INT(4, mounted_write(client, "ping"));

	char buffer[8] = "";

	TEST_ASSERT_EQUAL_INT(4, ocre_vfs_read(accepted, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_STRING("ping", buffer);
	ocre_vfs_close(accepted);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(client, buffer, sizeof(buffer), 0, false, NULL));
	ocre_vfs_close(client);
	ocre_vfs_close(server);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, open_path(path, false, &client));
}

/* What the options allow. The others are not in the list, and fail with another error than a file that does not exist.
 */

static void test_allowed(void)
{
	static const struct {
		const char *options;
		const char *allowed; /* One letter for each directory */
	} cases[] = {
		{"net", "tludns"},
		{"net,connect", "t--n-s"},
		{"net,listen", "-l---s"},
		{"net,udp", "--udns"},
		{"net,connect,listen", "tl--ns"},
		{"net,listen,udp", "-ludns"},
		{"net,udp,connect", "t-udns"},
		{"net,connect,listen,udp", "tludns"},
	};
	static const struct {
		const char *name, *path;
		char letter;
	} files[] = {
		{"tcp", "tcp/127.0.0.1:1", 't'}, {"tcp-listen", "tcp-listen/0", 'l'},
		{"udp", "udp/127.0.0.1:9", 'u'}, {"udp-listen", "udp-listen/0", 'd'},
		{"dns", "dns/127.0.0.1", 'n'},	 {"sockets", NULL, 's'},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		unsigned int listed = 0;
		char name[16];

		TEST_ASSERT_TRUE(mounted_create(cases[i].options));

		for (size_t j = 0; j < sizeof(files) / sizeof(files[0]); j++) {
			const bool allowed = strchr(cases[i].allowed, files[j].letter);
			struct ocre_vfs_stat st;
			struct ocre_vfs_file *file;

			TEST_ASSERT_EQUAL_INT(allowed ? 0 : -EACCES, mounted_stat(files[j].name, &st));
			TEST_ASSERT_EQUAL_INT(allowed ? -ENOENT : -EACCES,
					      mounted_readdir(files[j].name, 0, name, sizeof(name)));

			if (allowed) {
				TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", listed++, name, sizeof(name)));
				TEST_ASSERT_EQUAL_STRING(files[j].name, name);
			}

			if (!files[j].path) {
				continue;
			}

			const int rc = mounted_open_path(files[j].path, OCRE_VFS_READ, false, &file);

			if (!rc) {
				ocre_vfs_close(file);
			}

			if (files[j].letter == 't' && allowed) {
				TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, rc);
			} else {
				TEST_ASSERT_EQUAL_INT(allowed ? 0 : -EACCES, rc);
			}
		}

		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("", listed, name, sizeof(name)));
		mounted_destroy();
	}

	/* Only one port for the servers */

	const int port = find_port();
	struct ocre_vfs_file *file;
	char text[64];

	snprintf(text, sizeof(text), "net,listen=%d", port);
	TEST_ASSERT_TRUE(mounted_create(text));

	static const char *const hosts[] = {"", "127.0.0.1:", "[::1]:"};

	for (int i = 0; i < 3; i++) {
		snprintf(text, sizeof(text), "tcp-listen/%s%d", hosts[i], port);
		ocre_vfs_close(path_file(text, OCRE_VFS_READ, false));
		snprintf(text, sizeof(text), "tcp-listen/%s%d", hosts[i], port ^ 1);
		TEST_ASSERT_EQUAL_INT(-EACCES, open_path(text, false, &file));
		snprintf(text, sizeof(text), "tcp-listen/%s0", hosts[i]);
		TEST_ASSERT_EQUAL_INT(-EACCES, open_path(text, false, &file));
	}
}

/* A server that waits for its first client in the queue of the system. The next one waits until this one is accepted.
 */

static int listen_full(int *port, int *waiting_client)
{
	union test_address address;
	socklen_t len = sizeof(address);
	int fd = bind_to(AF_INET, 0);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

#ifdef __NuttX__
	/* There, 0 really means that no client can wait */

	TEST_ASSERT_EQUAL_INT(0, listen(fd, 1));
#else
	TEST_ASSERT_EQUAL_INT(0, listen(fd, 0));
#endif

	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, &address.any, &len));
	*port = ntohs(address.ip4.sin_port);
	*waiting_client = connect_to(AF_INET, *port);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, *waiting_client);

	return fd;
}

static void test_sockets(void)
{
	struct ocre_vfs_file *server, *client, *accepted, *file;
	char path[64], local[64], remote[64], name[8];
	int64_t timeout;

	TEST_ASSERT_TRUE(mounted_create("net"));

	/* They begin with 1, in the order in which they were opened */

	server = path_file("tcp-listen/127.0.0.1:0", OCRE_VFS_READ, false);
	TEST_ASSERT_EQUAL_UINT64(1, get_id(server));

	/* What fails gets no number */

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_accept(server, true, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-EACCES, open_path("udp/224.0.0.1:9", false, &file));

	const int port = get_port(server);

	snprintf(local, sizeof(local), "127.0.0.1:%d", port);
	expect_info(server, "listening", local, "");
	snprintf(path, sizeof(path), "tcp/127.0.0.1:%d", port);
	client = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	TEST_ASSERT_EQUAL_UINT64(2, get_id(client));
	accepted = accept_client(server);
	TEST_ASSERT_EQUAL_UINT64(3, get_id(accepted));
	snprintf(remote, sizeof(remote), "127.0.0.1:%d", get_port(client));
	expect_info(client, "connected", remote, local);
	expect_info(accepted, "connected", local, remote);

	for (int i = 0; i < 3; i++) {
		snprintf(path, sizeof(path), "%d", i + 1);
		TEST_ASSERT_EQUAL_INT(0, mounted_readdir("sockets", i, name, sizeof(name)));
		TEST_ASSERT_EQUAL_STRING(path, name);
	}

	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("sockets", 3, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, mounted_readdir("sockets", 0, name, 1));
	check_type("sockets/2", OCRE_VFS_CHARACTER_DEVICE);
	TEST_ASSERT_EQUAL_INT(-EACCES, open_path("sockets/2", false, &file));
	fail_alloc_start(4);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open_path("sockets/2", OCRE_VFS_READ, false, &file));
	TEST_ASSERT_TRUE(fail_alloc_stop());

	/* The file has what was there when it was opened, and the address of a client that is gone is still known. No
	 * number is used again. */

	file = path_file("sockets/2", OCRE_VFS_READ, false);
	ocre_vfs_close(client);
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_stat("sockets/2", &(struct ocre_vfs_stat){0}));
	snprintf(path, sizeof(path), "state connected\nlocal %s\nremote %s\n", remote, local);
	mounted_expect(file, path);
	mounted_expect(file, "");
	ocre_vfs_close(file);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(accepted, name, 1, 0, false, NULL));
	expect_info(accepted, "connected", local, remote);
	ocre_vfs_close(accepted);

	int fd;

#ifndef __NuttX__
	/* Also if the connection had an error before accept(). NuttX does not give such a connection to anybody. */

	const struct linger linger = {.l_onoff = 1};
	struct sockaddr_in address;
	socklen_t len = sizeof(address);

	fd = connect_to(AF_INET, port);

	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, (struct sockaddr *)&address, &len));
	snprintf(remote, sizeof(remote), "127.0.0.1:%d", ntohs(address.sin_port));
	setsockopt(fd, SOL_SOCKET, SO_LINGER, &linger, sizeof(linger));
	close(fd);
	accepted = accept_client(server);
	TEST_ASSERT_EQUAL_UINT64(4, get_id(accepted));
	expect_info(accepted, "connected", local, remote);
	ocre_vfs_close(accepted);
#endif
	ocre_vfs_close(server);

	/* The result of connect() without waiting */

	int full_port;
	const int full = listen_full(&full_port, &fd);

	snprintf(path, sizeof(path), "tcp/127.0.0.1:%d", full_port);
	client = path_file(path, OCRE_VFS_READ, true);
	snprintf(local, sizeof(local), NOT_CONNECTED_LOCAL ":%d", get_port(client));
	expect_info(client, "connecting", local, path + 4);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(client, &timeout));
	ocre_vfs_close(client);
	close(full);
	close(fd);

	set_answer(0, EAI_AGAIN);
	set_gate(true);
	client = path_file("tcp/name:80", OCRE_VFS_READ, true);
	expect_info(client, "connecting", "", "");
	set_gate(false);

	while (!ocre_vfs_poll(client, &timeout)) {
		usleep(1000);
	}

	expect_info(client, "failed", "", "");
	ocre_vfs_close(client);

	/* Nobody asked the file itself before */

	set_answer(1, 0);
	set_gate(true);
	snprintf(path, sizeof(path), "tcp/name:%d", port);
	client = path_file(path, OCRE_VFS_READ, true);
	set_gate(false);

	char text[256];

	do {
		usleep(1000);
		get_info(client, text);
	} while (strstr(text, "connecting"));

	snprintf(remote, sizeof(remote), "127.0.0.1:%d", port);
	expect_info(client, "failed", "", remote);
	ocre_vfs_close(client);
}

/* A server only for one address, or only for one family */

/* Keeps a port of 127.0.0.1 or ::1 without listening, so nobody else can answer there. Returns -1 if it is in use. */

static int keep_port(int family, int port)
{
	const int fd = bind_to(family, port);

	if (fd < 0) {
		TEST_ASSERT_EQUAL_INT(EADDRINUSE, errno);
	}

	return fd;
}

static void close_kept(const int fds[2])
{
	for (int i = 0; i < 2; i++) {
		if (fds[i] >= 0) {
			close(fds[i]);
		}
	}
}

static void test_own_address(void)
{
	static const struct {
		const char *host;
		bool ip4, ip6;
	} cases[] = {
		{"", true, TCP_HAS_BOTH},
		{"127.0.0.1:", true, false},
		{"[::1]:", false, true},
		{"0.0.0.0:", true, false},
		{"[::]:", false, true},
#ifndef OCRE_TEST_BOARD_DIRECTORY
		/* An interface of a board has one address */
		{"127.0.0.2:", false, false},
#endif
	};
	struct ocre_vfs_file *server;
	char path[64];

	TEST_ASSERT_TRUE(mounted_create("net"));

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int port;
		int kept[2] = {-1, -1};

		snprintf(path, sizeof(path), "tcp-listen/%s0", cases[i].host);

		/* The system chooses a port that is free for this address. For the other one, another program can have
		 * a server there. Then try the next port.
		 */

		for (int attempt = 0;; attempt++) {
			TEST_ASSERT_LESS_THAN_INT_MESSAGE(20, attempt, path);

			server = path_file(path, OCRE_VFS_READ, false);
			port = get_port(server);
			TEST_ASSERT_GREATER_THAN_INT(0, port);

			kept[0] = cases[i].ip4 ? -1 : keep_port(AF_INET, port);
			kept[1] = cases[i].ip6 ? -1 : keep_port(AF_INET6, port);

			if ((cases[i].ip4 || kept[0] >= 0) && (cases[i].ip6 || kept[1] >= 0)) {
				break;
			}

			close_kept(kept);
			ocre_vfs_close(server);
		}

		if (cases[i].ip4) {
			check_server(server, AF_INET, port);
		} else {
			TEST_ASSERT_EQUAL_INT_MESSAGE(-1, connect_to(AF_INET, port), path);
		}

		if (cases[i].ip6) {
			check_server(server, AF_INET6, port);
		} else {
			TEST_ASSERT_EQUAL_INT_MESSAGE(-1, connect_to(AF_INET6, port), path);
		}

		close_kept(kept);
		ocre_vfs_close(server);
	}

	/* The address of somebody else */

	TEST_ASSERT_EQUAL_INT(NOT_OUR_ADDRESS, open_path("tcp-listen/192.0.2.1:0", false, &server));
	TEST_ASSERT_EQUAL_INT(NOT_OUR_ADDRESS, open_path("udp-listen/192.0.2.1:0", false, &server));

	/* Another family would not help here */

	fail_ip6 = EAFNOSUPPORT;
	TEST_ASSERT_EQUAL_INT(-EAFNOSUPPORT, open_path("tcp-listen/[::1]:0", false, &server));
}

/* A socket for UDP of the test, on 127.0.0.1 or ::1 */

static int udp_on(int family, int *port)
{
	union test_address address;
	socklen_t len = fill_address(&address, family, 0);
	int fd = __real_socket(family, SOCK_DGRAM, 0);

	TEST_ASSERT_EQUAL_INT(0, bind(fd, &address.any, len));
	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, &address.any, &len));
	*port = ntohs(family == AF_INET ? address.ip4.sin_port : address.ip6.sin6_port);

	return fd;
}

/* Waits for one datagram, and checks all of it */

static void expect_datagram(struct ocre_vfs_file *file, const char *expected)
{
	char buffer[256] = "";
	const ssize_t size = ocre_vfs_read(file, buffer, sizeof(buffer) - 1, 0, false, NULL);

	TEST_ASSERT_EQUAL_INT(strlen(expected), size);
	TEST_ASSERT_EQUAL_STRING(expected, buffer);
}

static void test_udp_client(void)
{
	static char large[DATAGRAM_MAX + 1];
	struct ocre_vfs_file *file, *other;
	char path[64], local[64], buffer[16] = "";
	int64_t timeout;
	int port;
	int fd = udp_on(AF_INET, &port);

	/* The first address of the name is for everybody, so it is not used */

	TEST_ASSERT_TRUE(mounted_create("net,udp"));
	set_answer(1, 0);

	static const char *const hosts[] = {"127.0.0.1", "name"};

	for (int i = 0; i < 2; i++) {
		struct sockaddr_in peer;
		socklen_t len = sizeof(peer);

		snprintf(path, sizeof(path), "udp/%s:%d", hosts[i], port);
		check_type(path, OCRE_VFS_SOCKET_DGRAM);
		file = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);
		snprintf(path, sizeof(path), "127.0.0.1:%d", port);
		snprintf(local, sizeof(local), NOT_CONNECTED_LOCAL ":%d", get_port(file));
		expect_info(file, "open", local, path);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, sizeof(buffer), 0, true, NULL));
		TEST_ASSERT_EQUAL_INT(3, mounted_write(file, "one"));
		TEST_ASSERT_EQUAL_INT(3, mounted_write(file, "two"));

		/* Two writes are two datagrams */

		TEST_ASSERT_EQUAL_INT(3, recvfrom(fd, buffer, sizeof(buffer), 0, (struct sockaddr *)&peer, &len));
		TEST_ASSERT_EQUAL_STRING("one", buffer);
		TEST_ASSERT_EQUAL_INT(3, recv(fd, buffer, sizeof(buffer), 0));
		TEST_ASSERT_EQUAL_STRING("two", buffer);

		/* What does not fit is lost, and the next read gets the next datagram */

		TEST_ASSERT_EQUAL_INT(6, sendto(fd, "answer", 6, 0, (struct sockaddr *)&peer, len));
		TEST_ASSERT_EQUAL_INT(4, sendto(fd, "next", 4, 0, (struct sockaddr *)&peer, len));
		TEST_ASSERT_EQUAL_INT(2, ocre_vfs_read(file, buffer, 2, 0, false, NULL));
		TEST_ASSERT_EQUAL_INT(0, memcmp(buffer, "an", 2));
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
		expect_datagram(file, "next");

		/* It has no end, and no clients */

		TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
		TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(file, true, NULL, &other));
		ocre_vfs_close(file);
	}

	/* The largest datagram. One more byte is not sent in two parts. */

	snprintf(path, sizeof(path), "udp/127.0.0.1:%d", port);
	file = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	TEST_ASSERT_EQUAL_INT(DATAGRAM_MAX, ocre_vfs_write(file, large, DATAGRAM_MAX, 0, false, NULL));
#ifndef OCRE_TEST_BOARD_DIRECTORY
	/* The limit of UDP. On a board, DATAGRAM_MAX is smaller than that, so one more byte is no error there. */

	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, ocre_vfs_write(file, large, DATAGRAM_MAX + 1, 0, false, NULL));
#endif
	TEST_ASSERT_EQUAL_INT(DATAGRAM_MAX, recv(fd, large, sizeof(large), 0));

	close(fd);

#ifndef OCRE_TEST_BOARD_DIRECTORY
	/* Nobody is there anymore. This is an error of one datagram, and not of the file. NuttX and Zephyr do not tell
	 * it.
	 */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "x"));
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, ocre_vfs_read(file, buffer, 1, 0, false, NULL));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, 1, 0, true, NULL));
		TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "x"));
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, mounted_write(file, "x"));
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	}
#endif

	ocre_vfs_close(file);

	/* For IPv6, also with a name whose other addresses are for many */

	fd = udp_on(AF_INET6, &port);
	other_address = "::1";
	set_answer(0, 0);
	snprintf(path, sizeof(path), "udp/name-other:%d", port);
	file = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	snprintf(path, sizeof(path), "[::1]:%d", port);
	snprintf(local, sizeof(local), NOT_CONNECTED_IPV6 ":%d", get_port(file));
	expect_info(file, "open", local, path);
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "x"));
	TEST_ASSERT_EQUAL_INT(1, recv(fd, buffer, sizeof(buffer), 0));
	ocre_vfs_close(file);
	close(fd);

	static const char *const many[] = {"224.0.0.251", "255.255.255.255", "[ff02::fb]", "[::ffff:224.0.0.1]",
					   "name-other"};

	other_address = "239.1.2.3";

	for (size_t i = 0; i < sizeof(many) / sizeof(many[0]); i++) {
		snprintf(path, sizeof(path), "udp/%s:5353", many[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-EACCES, open_path(path, false, &file), path);
	}

	set_answer(0, EAI_NONAME);
	TEST_ASSERT_EQUAL_INT(-EHOSTUNREACH, open_path("udp/name:1", false, &file));
}

/* Sends TEXT to an address from a file for everybody. Returns the size without the line. */

static int send_to(struct ocre_vfs_file *file, const char *host, int port, const char *text)
{
	char buffer[256];
	const int line = snprintf(buffer, sizeof(buffer), "%s:%d\n", host, port);

	snprintf(buffer + line, sizeof(buffer) - line, "%s", text);

	const int rc = mounted_write(file, buffer);

	return rc < 0 ? rc : rc - line;
}

/* A client of the server, and somebody who is not there */
static void check_udp_server(struct ocre_vfs_file *server, bool is_ip6)
{
	const int port = get_port(server);
	char path[64], text[128];
	int64_t timeout;
	int nobody = 0;

	/* What was read can be written back */

	const char *host = is_ip6 ? "[::1]" : "127.0.0.1";
	int client_port;
	int fd = udp_on(is_ip6 ? AF_INET6 : AF_INET, &client_port);

	TEST_ASSERT_EQUAL_INT(5, send_to(server, host, client_port, "first"));
	TEST_ASSERT_EQUAL_INT(5, recv(fd, text, sizeof(text), 0));

	union test_address address;
	const socklen_t len = fill_address(&address, is_ip6 ? AF_INET6 : AF_INET, port);

	TEST_ASSERT_EQUAL_INT(0, connect(fd, &address.any, len));
	TEST_ASSERT_EQUAL_INT(4, send(fd, "ping", 4, 0));

	const int size = (int)ocre_vfs_read(server, text, sizeof(text) - 1, 0, false, NULL);

	TEST_ASSERT_GREATER_THAN_INT(0, size);
	text[size] = '\0';
	snprintf(path, sizeof(path), "%s:%d\nping", host, client_port);
	TEST_ASSERT_EQUAL_STRING(path, text);
	TEST_ASSERT_EQUAL_INT(size, mounted_write(server, text));
	TEST_ASSERT_EQUAL_INT(4, recv(fd, text, sizeof(text), 0));
	TEST_ASSERT_EQUAL_INT(0, memcmp(text, "ping", 4));

	/* Only the line is an empty datagram, in both directions */

	TEST_ASSERT_EQUAL_INT(0, send_to(server, host, client_port, ""));
	TEST_ASSERT_EQUAL_INT(1, poll(&(struct pollfd){.fd = fd, .events = POLLIN}, 1, 10000));
	TEST_ASSERT_EQUAL_INT(0, recv(fd, text, sizeof(text), MSG_DONTWAIT));
	TEST_ASSERT_EQUAL_INT(0, send(fd, "", 0, 0));
	snprintf(path, sizeof(path), "%s:%d\n", host, client_port);
	expect_datagram(server, path);

	/* The line needs room for the longest address, or nothing is read. Of the data, the rest is lost. */

	TEST_ASSERT_EQUAL_INT(10, send(fd, "0123456789", 10, 0));
	TEST_ASSERT_EQUAL_INT(4, send(fd, "next", 4, 0));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_read(server, text, 64, 0, false, NULL));
	snprintf(path, sizeof(path), "%s:%d\n0123", host, client_port);
	TEST_ASSERT_EQUAL_INT(strlen(path), ocre_vfs_read(server, text, 68, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, memcmp(path, text, strlen(path)));
	snprintf(path, sizeof(path), "%s:%d\nnext", host, client_port);
	expect_datagram(server, path);
	close(fd);

	/* Nobody is there. The answer is about somebody else for the next datagram, so the file does not tell it. */

	close(udp_on(is_ip6 ? AF_INET6 : AF_INET, &nobody));
	TEST_ASSERT_EQUAL_INT(1, send_to(server, host, nobody, "x"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(server, &timeout));
}

static void test_udp_server(void)
{
	struct ocre_vfs_file *server, *one, *file;
	char path[64], text[128];
	int64_t timeout;

	TEST_ASSERT_TRUE(mounted_create("net,udp"));
	check_type("udp-listen/0", OCRE_VFS_SOCKET_DGRAM);
	server = path_file("udp-listen/0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	const int port = get_port(server);

	snprintf(text, sizeof(text), "[::]:%d", port);
	expect_info(server, "open", text, "");
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(server, &timeout));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(server, true, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(server, OCRE_VFS_READ));

	/* With SO_REUSEADDR, two of them could have the same port */

	snprintf(path, sizeof(path), "udp-listen/%d", port);
	TEST_ASSERT_EQUAL_INT(-EADDRINUSE, open_path(path, false, &file));

	check_udp_server(server, true);

	static const struct {
		const char *text;
		int error;
	} invalid[] = {
		{"hello", -EINVAL},
		{"\n", -EINVAL},
		{"127.0.0.1:9", -EINVAL},
		{"127.0.0.1:0\nx", -EINVAL},
		{"127.0.0.1\nx", -EINVAL},
		{"127.0.0.1:9 \nx", -EINVAL},
		{"127.0.0.1:65536\nx", -EINVAL},
		{" 127.0.0.1:9\nx", -EINVAL},
		{"name:9\nx", -EINVAL},
		{"::1:9\nx", -EINVAL},
		{"[::1]\nx", -EINVAL},
		{"[::1%x]:9\nx", -EINVAL},
		{"[::1%]:9\nx", -EINVAL},
		{"[::1%4294967296]:9\nx", -EINVAL},
		{"[1111:2222:3333:4444:5555:6666:7777:8888:9999:aaaa:bbbb:cccc:dddd:eeee]:9\nx", -EINVAL},
		{"0000000000000000000000000000000000000000000000000000000000000127.0.0.1:9\nx", -EINVAL},
		{"224.0.0.251:5353\nx", -EACCES},
		{"255.255.255.255:9\nx", -EACCES},
		{"[ff02::1]:9\nx", -EACCES},
		{"[::ffff:239.0.0.1]:9\nx", -EACCES},
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(invalid[i].error, mounted_write(server, invalid[i].text),
					      invalid[i].text);
	}

	/* A '\0' in the line */

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_write(server, "127.0.0.1:9\0\nx", 14, 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_write(server, "127.0.0.1:9", 12, 0, false, NULL));

	/* Only one family. The other one is an address that the socket cannot reach. */

	one = path_file("udp-listen/0.0.0.0:0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	TEST_ASSERT_EQUAL_INT(-EAFNOSUPPORT, send_to(one, "[::1]", port, "x"));
	TEST_ASSERT_EQUAL_INT(1, send_to(one, "127.0.0.1", port, "4"));
	snprintf(path, sizeof(path), "127.0.0.1:%d\n4", get_port(one));
	expect_datagram(server, path);
	ocre_vfs_close(one);
	one = path_file("udp-listen/[::1]:0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	TEST_ASSERT_EQUAL_INT(-EAFNOSUPPORT, send_to(one, "127.0.0.1", port, "x"));
	TEST_ASSERT_EQUAL_INT(1, send_to(one, "[::1]", port, "6"));
	snprintf(path, sizeof(path), "[::1]:%d\n6", get_port(one));
	expect_datagram(server, path);
	ocre_vfs_close(one);
	TEST_ASSERT_EQUAL_INT(-EACCES, open_path("udp-listen/224.0.0.251:5353", false, &file));
	TEST_ASSERT_EQUAL_INT(-EACCES, open_path("udp-listen/[ff02::fb]:5353", false, &file));
	ocre_vfs_close(server);

	/* A system without IPv6 */

	fail_ip6 = EAFNOSUPPORT;
	one = path_file("udp-listen/0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	snprintf(path, sizeof(path), "0.0.0.0:%d", get_port(one));
	expect_info(one, "open", path, "");
	TEST_ASSERT_EQUAL_INT(-EAFNOSUPPORT, send_to(one, "[::1]", 9, "x"));
	ocre_vfs_close(one);
}

/* The same server as in test_udp_server(), which is for both families */
static void test_udp_server_ip4(void)
{
#ifdef __NuttX__
	KNOWN_BUG("NuttX cannot send to IPv4 from a socket for both families");
#endif

	TEST_ASSERT_TRUE(mounted_create("net,udp"));

	struct ocre_vfs_file *server = path_file("udp-listen/0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	check_udp_server(server, false);
	ocre_vfs_close(server);
}

/* The largest datagram for everybody */

static void test_udp_size(void)
{
	static char buffer[DATAGRAM_MAX + 1 + 64];
	char path[32];
	int port;
	int fd = udp_on(AF_INET, &port);

	TEST_ASSERT_TRUE(mounted_create("net"));

	struct ocre_vfs_file *file = path_file("udp-listen/127.0.0.1:0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	const int line = snprintf(buffer, sizeof(buffer), "127.0.0.1:%d\n", port);

	memset(buffer + line, 'x', sizeof(buffer) - line);
	TEST_ASSERT_EQUAL_INT(line + DATAGRAM_MAX, ocre_vfs_write(file, buffer, line + DATAGRAM_MAX, 0, false, NULL));
#ifndef OCRE_TEST_BOARD_DIRECTORY
	/* As in test_udp_client(): on a board, this is not the limit */

	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, ocre_vfs_write(file, buffer, line + DATAGRAM_MAX + 1, 0, false, NULL));
#endif
	TEST_ASSERT_EQUAL_INT(DATAGRAM_MAX, recv(fd, buffer, sizeof(buffer), 0));

	union test_address address;
	const socklen_t len = fill_address(&address, AF_INET, get_port(file));

	TEST_ASSERT_EQUAL_INT(DATAGRAM_MAX, sendto(fd, buffer, DATAGRAM_MAX, 0, &address.any, len));
	memset(buffer, 0, sizeof(buffer));
	TEST_ASSERT_EQUAL_INT(line + DATAGRAM_MAX, ocre_vfs_read(file, buffer, DATAGRAM_MAX + 64, 0, false, NULL));
	snprintf(path, sizeof(path), "127.0.0.1:%d\nx", port);
	TEST_ASSERT_EQUAL_INT(0, memcmp(path, buffer, strlen(path)));
	TEST_ASSERT_EQUAL_CHAR('x', buffer[line + DATAGRAM_MAX - 1]);
	ocre_vfs_close(file);
	close(fd);
}

static int read_waiting(void *arg)
{
	char buffer[128];

	return (int)ocre_vfs_read(arg, buffer, sizeof(buffer), 0, false, NULL);
}

/* One thread waits for a datagram, and another one uses the same file */

/* Zephyr tells at once that it has no buffer. This is the same as EAGAIN, but not forever. */

static void test_udp_no_buffer(void)
{
	char path[64], line[64], buffer[16] = "";
	int port;
	int fd = udp_on(AF_INET, &port);

	TEST_ASSERT_TRUE(mounted_create("net,udp"));
	snprintf(path, sizeof(path), "udp/127.0.0.1:%d", port);

	struct ocre_vfs_file *client = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	struct ocre_vfs_file *server = path_file("udp-listen/127.0.0.1:0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	snprintf(line, sizeof(line), "127.0.0.1:%d\none", port);

	for (int i = 0; i < 2; i++) {
		full_until_send = 3;

		if (i) {
			TEST_ASSERT_EQUAL_INT(strlen(line), ocre_vfs_write(server, line, strlen(line), 0, false, NULL));
		} else {
			TEST_ASSERT_EQUAL_INT(3, ocre_vfs_write(client, "one", 3, 0, false, NULL));
		}

		TEST_ASSERT_EQUAL_INT(0, full_until_send);
		TEST_ASSERT_EQUAL_INT(3, recv(fd, buffer, sizeof(buffer), 0));
		TEST_ASSERT_EQUAL_STRING("one", buffer);
	}

	full_until_send = 1;
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_write(client, "x", 1, 0, true, NULL));

	/* It is counted from the first one again */

	for (int i = 0; i < 2; i++) {
		full_until_send = -1;
		TEST_ASSERT_EQUAL_INT(-ENOBUFS, ocre_vfs_write(client, "x", 1, 0, false, NULL));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_write(client, "x", 1, 0, true, NULL));
		full_until_send = 0;
		TEST_ASSERT_EQUAL_INT(1, mounted_write(client, "x"));
	}

	/* After a pause too, because it is another datagram */

	full_until_send = -1;
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_write(client, "x", 1, 0, true, NULL));
	usleep(1100000);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_write(client, "x", 1, 0, true, NULL));
	full_until_send = 0;

	ocre_vfs_close(client);
	ocre_vfs_close(server);
	close(fd);
}

static void test_udp_two_threads(void)
{
	struct worker worker;
	struct sockaddr_in peer;
	socklen_t len = sizeof(peer);
	char text[64], buffer[8];
	int port;
	const int fd = udp_on(AF_INET, &port);

	TEST_ASSERT_TRUE(mounted_create("net"));

	struct ocre_vfs_file *file = path_file("udp-listen/127.0.0.1:0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	worker_start(&worker, read_waiting, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	/* The other one can still write, and the first one gets the answer */

	snprintf(text, sizeof(text), "127.0.0.1:%d\nhello", port);
	TEST_ASSERT_EQUAL_INT(strlen(text), mounted_write(file, text));
	TEST_ASSERT_EQUAL_INT(5, recvfrom(fd, buffer, sizeof(buffer), 0, (struct sockaddr *)&peer, &len));
	TEST_ASSERT_EQUAL_INT(5, sendto(fd, buffer, 5, 0, (struct sockaddr *)&peer, len));
	TEST_ASSERT_EQUAL_INT(strlen(text), worker_join(&worker));
	close(fd);

#ifndef __ZEPHYR__
	/* To itself */

	worker_start(&worker, read_waiting, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	snprintf(text, sizeof(text), "127.0.0.1:%d\nhello", get_port(file));
	TEST_ASSERT_EQUAL_INT(strlen(text), mounted_write(file, text));
	TEST_ASSERT_EQUAL_INT(strlen(text), worker_join(&worker));
#endif

	worker_start(&worker, read_waiting, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_interrupt(mounted_vfs);
	TEST_ASSERT_EQUAL_INT(-EINTR, worker_join(&worker));
	ocre_vfs_close(file);
}

/* A container cannot use all the sockets */

static void test_limit(void)
{
	static struct ocre_vfs_file *files[CONFIG_OCRE_VFS_NET_SOCKETS];
	const int port = find_port();
	struct ocre_vfs_file *file;
	char path[32];

	TEST_ASSERT_TRUE(mounted_create("net"));
	snprintf(path, sizeof(path), "tcp-listen/%d", port);
	TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &files[0]));
	TEST_ASSERT_EQUAL_INT(0, open_path("udp-listen/0", false, &files[2]));

	/* These do not have a socket yet, because the address is not known */

	set_gate(true);

	for (int i = 1; i < CONFIG_OCRE_VFS_NET_SOCKETS; i++) {
		if (!files[i]) {
			TEST_ASSERT_EQUAL_INT(0, open_path("tcp/name:1", true, &files[i]));
		}
	}

	int fd = connect_to(AF_INET, port);

	TEST_ASSERT_EQUAL_INT(-EMFILE, open_path("tcp/name:1", true, &file));
	TEST_ASSERT_EQUAL_INT(-EMFILE, open_path("udp-listen/0", true, &file));
	TEST_ASSERT_EQUAL_INT(-EMFILE, ocre_vfs_accept(files[0], false, NULL, &file));

	/* But it can still ask about them */

	expect_all("dns/127.0.0.1", "127.0.0.1\n");
	TEST_ASSERT_EQUAL_INT(port, get_port(files[0]));

	/* The client has waited */

	ocre_vfs_close(files[1]);
	files[1] = accept_client(files[0]);
	set_gate(false);

	for (int i = 0; i < CONFIG_OCRE_VFS_NET_SOCKETS; i++) {
		ocre_vfs_close(files[i]);
	}

	close(fd);
}

static void test_interface(void)
{
	const int port = find_port();
	struct ocre_vfs_file *file;
	char path[32];

	/* Everything in this process arrives there */

	mount_server(port, ",interface=lo");
	file = mounted_file(OCRE_VFS_READ, false);
	check_server(file, AF_INET, port);
	ocre_vfs_close(file);
	mounted_destroy();

	/* The same with UDP */

	TEST_ASSERT_TRUE(mounted_create("net,interface=lo"));
	file = path_file("udp-listen/0", OCRE_VFS_READ | OCRE_VFS_WRITE, false);
	snprintf(path, sizeof(path), "udp/127.0.0.1:%d", get_port(file));

	struct ocre_vfs_file *client = path_file(path, OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	TEST_ASSERT_EQUAL_INT(1, mounted_write(client, "x"));
	snprintf(path, sizeof(path), "127.0.0.1:%d\nx", get_port(client));
	expect_datagram(file, path);
	ocre_vfs_close(client);
	ocre_vfs_close(file);
	mounted_destroy();

	/* An interface can appear later. Also a name that is too long is only missing. */

	static const char *const missing[] = {"net,interface=missing0", "net,interface=lo-and-something-else"};

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_TRUE(mounted_create(missing[i]));
		snprintf(path, sizeof(path), "tcp-listen/%d", port);
		TEST_ASSERT_EQUAL_INT(-ENODEV, open_path(path, false, &file));
		TEST_ASSERT_EQUAL_INT(-ENODEV, open_path("udp-listen/0", false, &file));
		TEST_ASSERT_EQUAL_INT(-ENODEV, open_path("udp/127.0.0.1:1", false, &file));
		TEST_ASSERT_EQUAL_INT(-ENODEV, open_path("tcp/127.0.0.1:1", false, &file));
		mounted_destroy();
	}

	/* If the system cannot do it, there is no container */

	static const int errors[] = {EPERM, ENOTSUP};

	for (int i = 0; i < 2; i++) {
		fail_interface = errors[i];
		TEST_ASSERT_FALSE(mounted_create("net,interface=lo"));
	}

	fail_interface = 0;
	fail_sockets = 2;
	TEST_ASSERT_FALSE(mounted_create("net,interface=lo"));

	/* The mount and the name, after the virtual files, the text, the options, the path and the list of mounts */

	for (int i = 1; i <= 2; i++) {
		fail_alloc_start(5 + i);
		TEST_ASSERT_FALSE(mounted_create("net,interface=lo"));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}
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
	RUN_TEST(test_same_name);
	RUN_TEST(test_shared_error);
	RUN_TEST(test_unmount_while_resolving);
	RUN_TEST(test_any_server);
	RUN_TEST(test_several_names);
	RUN_TEST(test_slow_name);
	RUN_TEST(test_dns);
	RUN_TEST(test_server);
	RUN_TEST(test_end_accept);
	RUN_TEST(test_only_ip4);
	RUN_TEST(test_net);
	RUN_TEST(test_allowed);
	RUN_TEST(test_sockets);
	RUN_TEST(test_own_address);
	RUN_TEST(test_udp_client);
	RUN_TEST(test_udp_server);
	RUN_TEST(test_udp_server_ip4);
	RUN_TEST(test_udp_size);
	RUN_TEST(test_udp_no_buffer);
	RUN_TEST(test_udp_two_threads);
	RUN_TEST(test_limit);
	RUN_TEST(test_interface);

	return UNITY_END();
}
