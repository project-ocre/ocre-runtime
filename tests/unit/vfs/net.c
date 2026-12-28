/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The drivers tcp_client, tcp_server and net. They find the names that the test knows, and connect to servers in this
 * process. */

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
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

static int fail_ip6;	  /* If not 0, sockets for IPv6 fail with this */
static int fail_both;	  /* A socket for IPv6 cannot be for IPv4 too */
static int fail_bind_ip6; /* The same for bind() */
static int fail_interface;
static int fail_accept; /* The next accept() */
static int keep_alive;	/* Atomic. How many connections have it */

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

	if (strncmp(host, "name", 4)) {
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

	if (domain == AF_INET6 && fail_ip6) {
		errno = fail_ip6;
		return -1;
	}

	return __real_socket(domain, type, protocol);
}

int __real_setsockopt(int fd, int level, int name, const void *value, socklen_t len);
int __real_bind(int fd, const struct sockaddr *address, socklen_t len);
int __real_accept(int fd, struct sockaddr *address, socklen_t *len);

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

int __wrap_accept(int fd, struct sockaddr *address, socklen_t *len)
{
	if (fail_accept) {
		errno = fail_accept;
		fail_accept = 0;
		return -1;
	}

	return __real_accept(fd, address, len);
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
	fail_ip6 = fail_both = fail_bind_ip6 = fail_interface = fail_accept = 0;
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
		"tcp_client,dst=name",
		"tcp_client,port=80",
		"tcp_client,dst,port=80",
		"tcp_client,dst=,port=80",
		"tcp_client,dst=name,port",
		"tcp_client,dst=name,port=0",
		"tcp_client,dst=name,port=65536",
		"tcp_client,dst=name,port=http",
		"tcp_client,interface",
		"tcp_client,interface=",
		"tcp_client,server",
		"tcp_server",
		"tcp_server,port",
		"tcp_server,port=0",
		"tcp_server,port=65536",
		"tcp_server,port=80,dst=name",
		"tcp_server,port=80,interface=",
		"net,port=80",
		"net,interface=",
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

	const int before = __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST);
	struct ocre_vfs_file *file = open_client(true);

	fail_thread = 0;
	check_echo(file, listener);

	/* A server that disappears is noticed */

	TEST_ASSERT_EQUAL_INT(before + 1, __atomic_load_n(&keep_alive, __ATOMIC_SEQ_CST));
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

		struct ocre_vfs_file *file = open_client(true);

		wait_until(&waiting, i);
		ocre_vfs_close(file);
		ocre_vfs_close(open_client(true));
		mounted_destroy();
	}

	set_gate(false);
	wait_until(&finished, 2);

	/* Let them end, or the sanitizer could see their memory as lost */

	usleep(50000);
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
	int listener = listen_on(1, &port);

	TEST_ASSERT_TRUE(mounted_create("tcp_client"));
	check_type("", OCRE_VFS_DIRECTORY);
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_readdir("name:80", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("x", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-EISDIR, open_path("", false, &file));
	check_paths("");

	static const char *const hosts[] = {"127.0.0.1", "name"};

	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof(path), "%s:%d", hosts[i], port);
		TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &file));
		check_echo(file, listener);
		TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_accept(file, true, NULL, &file));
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

/* One thread looks up all the names, one after the other */

static void test_several_names(void)
{
	struct ocre_vfs_file *files[6];
	int64_t timeout;
	char path[32];
	int port = 0;
	int listener = listen_on(1, &port);

	TEST_ASSERT_TRUE(mounted_create("tcp_client"));
	set_gate(true);

	/* name0, name1, name2, and all of them again */

	for (int i = 0; i < 6; i++) {
		snprintf(path, sizeof(path), "name%d:%d", i % 3, port);
		TEST_ASSERT_EQUAL_INT(0, open_path(path, true, &files[i]));
	}

	wait_until(&waiting, 1);

	/* The one that the thread is looking up now, and all with the name after it */

	ocre_vfs_close(files[0]);
	ocre_vfs_close(files[1]);
	ocre_vfs_close(files[4]);
	set_gate(false);

	static const int left[] = {2, 3, 5};

	for (int i = 0; i < 3; i++) {
		while (!ocre_vfs_poll(files[left[i]], &timeout)) {
		}

		TEST_ASSERT_EQUAL_INT(1, mounted_write(files[left[i]], "x"));
		ocre_vfs_close(files[left[i]]);
	}

	TEST_ASSERT_EQUAL_INT(1, most);
	TEST_ASSERT_EQUAL_INT(2, finished);
	close(listener);
}

/* A port that is free */

static int find_port(void)
{
	int port = 0;

	close(listen_on(1, &port));

	return port;
}

static int connect_to(int family, int port)
{
	struct sockaddr_in ip4 = {
		.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = htons(port)};
	struct sockaddr_in6 ip6 = {
		.sin6_family = AF_INET6, .sin6_addr = IN6ADDR_LOOPBACK_INIT, .sin6_port = htons(port)};
	int fd = __real_socket(family, SOCK_STREAM, 0);

	if (fd < 0) {
		return -1;
	}

	if (family == AF_INET ? connect(fd, (struct sockaddr *)&ip4, sizeof(ip4))
			      : connect(fd, (struct sockaddr *)&ip6, sizeof(ip6))) {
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
		check_server(server, AF_INET6, port);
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

static void test_net(void)
{
	const int port = find_port();
	struct ocre_vfs_file *server, *client, *accepted;
	struct ocre_vfs_stat st;
	char path[64], name[8];

	TEST_ASSERT_TRUE(mounted_create("net"));
	check_type("", OCRE_VFS_DIRECTORY);
	check_type("tcp", OCRE_VFS_DIRECTORY);
	check_type("listen", OCRE_VFS_DIRECTORY);
	TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("tcp", name);
	TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, mounted_readdir("", 1, name, 6));
	TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", 1, name, 7));
	TEST_ASSERT_EQUAL_STRING("listen", name);
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("", 2, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("tcp", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("listen", 0, name, sizeof(name)));
	check_paths("tcp/");

	static const char *const invalid[] = {"udp",	  "tcp2",	"tcpx/name:80", "listen/",	  "listen/0",
					      "listen/x", "listen/1/2", "listen/65536", "listen/name:80", "name:80"};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, mounted_stat(invalid[i], &st), invalid[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-ENOENT, open_path(invalid[i], false, &server), invalid[i]);
	}

	snprintf(path, sizeof(path), "listen/%d", port);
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

/* A container cannot use all the sockets */

static void test_limit(void)
{
	static struct ocre_vfs_file *files[CONFIG_OCRE_VFS_TCP_SOCKETS];
	const int port = find_port();
	struct ocre_vfs_file *file;
	char path[32];

	TEST_ASSERT_TRUE(mounted_create("net"));
	snprintf(path, sizeof(path), "listen/%d", port);
	TEST_ASSERT_EQUAL_INT(0, open_path(path, false, &files[0]));

	/* These do not have a socket yet, because the address is not known */

	set_gate(true);

	for (int i = 1; i < CONFIG_OCRE_VFS_TCP_SOCKETS; i++) {
		TEST_ASSERT_EQUAL_INT(0, open_path("tcp/name:1", true, &files[i]));
	}

	int fd = connect_to(AF_INET, port);

	TEST_ASSERT_EQUAL_INT(-EMFILE, open_path("tcp/name:1", true, &file));
	TEST_ASSERT_EQUAL_INT(-EMFILE, ocre_vfs_accept(files[0], false, NULL, &file));

	/* The client has waited */

	ocre_vfs_close(files[1]);
	files[1] = accept_client(files[0]);
	set_gate(false);

	for (int i = 0; i < CONFIG_OCRE_VFS_TCP_SOCKETS; i++) {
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

	/* An interface can appear later. Also a name that is too long is only missing. */

	static const char *const missing[] = {"net,interface=missing0", "net,interface=lo-and-something-else"};

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_TRUE(mounted_create(missing[i]));
		snprintf(path, sizeof(path), "listen/%d", port);
		TEST_ASSERT_EQUAL_INT(-ENODEV, open_path(path, false, &file));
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
	RUN_TEST(test_one_thread);
	RUN_TEST(test_shared_error);
	RUN_TEST(test_unmount_while_resolving);
	RUN_TEST(test_any_server);
	RUN_TEST(test_several_names);
	RUN_TEST(test_server);
	RUN_TEST(test_end_accept);
	RUN_TEST(test_only_ip4);
	RUN_TEST(test_net);
	RUN_TEST(test_limit);
	RUN_TEST(test_interface);

	return UNITY_END();
}
