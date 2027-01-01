/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver stream, with several containers. There are two programs: one with the way for Linux, and one with
 * STREAM_IN_MEMORY for the other systems. Both have to behave in the same way.
 */

#define _GNU_SOURCE

/* The boards only have this way */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define STREAM_IN_MEMORY
#endif

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef STREAM_IN_MEMORY
#include <sys/socket.h>
#include <sys/wait.h>
#endif

#include <unity.h>

#include <ocre/platform/config.h>
#include <ocre/vfs.h>
#include "../../../src/vfs/vfs_container.h"

#include "fail_alloc.h"
#include "files.h"
#include "worker.h"

#define LIST(...) ((const char *const[]){__VA_ARGS__, NULL})

#define NAME_64	  "a123456789012345678901234567890123456789012345678901234567890123"

#define QUEUE	  CONFIG_OCRE_VFS_STREAM_QUEUE
#define SIZE	  CONFIG_OCRE_VFS_STREAM_SIZE

#define RW	  (OCRE_VFS_READ | OCRE_VFS_WRITE)
#define ALL	  (RW | OCRE_VFS_HANGUP)

#ifndef STREAM_IN_MEMORY
static pid_t other_process; /* Of the test that runs now */
#endif

void setUp(void)
{
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();

#ifndef STREAM_IN_MEMORY
	if (other_process > 0) {
		kill(other_process, SIGKILL);
		waitpid(other_process, NULL, 0);
		other_process = 0;
	}
#endif

	tmp_dir_remove();
}

/* The files of a container, without a container. This one can be the server and the client of all the streams. */

static struct ocre_vfs *create_files(const char *workdir)
{
	struct ocre_vfs *vfs = ocre_vfs_create(
		LIST("/server=stream,name=a,server", "/client=stream,name=a",
		     "/packet-server=stream,name=p,server,packet", "/packet-client=stream,name=p,packet",
		     "/no-packet=stream,name=p", "/packet=stream,name=a,packet", "/other-bus=stream,name=a,bus=other"),
		workdir, NULL, NULL);

	if (vfs) {
		ocre_vfs_start(vfs);
	}

	return vfs;
}

/* These do not use the functions of Unity, because they are also for other threads and processes */

static int try_open(struct ocre_vfs *vfs, const char *path, int flags, bool nonblock, struct ocre_vfs_file **file)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	*file = NULL;
	ocre_vfs_find(vfs, path, &mount, &relative);

	return ocre_vfs_open(vfs, mount, relative, flags, nonblock, NULL, file);
}

static struct ocre_vfs_file *open_file(struct ocre_vfs *vfs, const char *path)
{
	struct ocre_vfs_file *file;

	return try_open(vfs, path, RW, false, &file) ? NULL : file;
}

static struct ocre_vfs_file *accept_file(struct ocre_vfs_file *server)
{
	struct ocre_vfs_file *file;

	return ocre_vfs_accept(server, true, NULL, &file) ? NULL : file;
}

static ssize_t read_now(struct ocre_vfs_file *file, void *buffer, size_t size)
{
	return ocre_vfs_read(file, buffer, size, 0, true, NULL);
}

static ssize_t write_now(struct ocre_vfs_file *file, const void *buffer, size_t size)
{
	return ocre_vfs_write(file, buffer, size, 0, true, NULL);
}

static int poll_now(struct ocre_vfs_file *file)
{
	int64_t timeout;

	return ocre_vfs_poll(file, &timeout);
}

static void expect_text(struct ocre_vfs_file *file, const char *text)
{
	char buffer[64] = "";

	TEST_ASSERT_EQUAL_INT(strlen(text), read_now(file, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING(text, buffer);
}

static void write_text(struct ocre_vfs_file *file, const char *text)
{
	TEST_ASSERT_EQUAL_INT(strlen(text), write_now(file, text, strlen(text)));
}

/* Both sides of a connection */

struct pair {
	struct ocre_vfs_file *server;
	struct ocre_vfs_file *client;
	struct ocre_vfs_file *accepted;
};

static struct pair connect_pair(struct ocre_vfs *vfs, bool packet)
{
	struct pair pair = {.server = open_file(vfs, packet ? "/packet-server" : "/server")};

	TEST_ASSERT_NOT_NULL(pair.server);
	pair.client = open_file(vfs, packet ? "/packet-client" : "/client");
	TEST_ASSERT_NOT_NULL(pair.client);
	pair.accepted = accept_file(pair.server);
	TEST_ASSERT_NOT_NULL(pair.accepted);

	return pair;
}

/* Nothing stays in the directory of the bus */

static void expect_no_files(const char *workdir)
{
#ifndef STREAM_IN_MEMORY
	char path[1024];

	snprintf(path, sizeof(path), "%s/buses/default", workdir);
	TEST_ASSERT_EQUAL_INT(0, rmdir(path));
	snprintf(path, sizeof(path), "%s/buses", workdir);
	TEST_ASSERT_EQUAL_INT(0, rmdir(path));
#else
	TEST_ASSERT_FALSE(tmp_exists("buses"));
	(void)workdir;
#endif
}

static void test_options(void)
{
	static const char *const valid[] = {
		"/x=stream,name=a",
		"/x=stream,name=a,server",
		"/x=stream,name=a.b_c-0,bus=default,packet",
		"/x=stream,name=" NAME_64 ",bus=" NAME_64 ",server,packet",
	};
	static const char *const invalid[] = {
		"/x=stream",
		"/x=stream,server",
		"/x=stream,name",
		"/x=stream,name=",
		"/x=stream,name=Upper",
		"/x=stream,name=.a",
		"/x=stream,name=a/b",
		"/x=stream,name=a\\,b",
		"/x=stream,name=" NAME_64 "4",
		"/x=stream,name=a,bus=",
		"/x=stream,name=a,bus=../default",
		"/x=stream,name=a,server=1",
		"/x=stream,name=a,packet=1",
		"/x=stream,name=a,ro",
		"/x=stream,topic=a",
	};

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		struct ocre_vfs *vfs = ocre_vfs_create(LIST(valid[i]), tmp_dir, NULL, NULL);

		TEST_ASSERT_NOT_NULL_MESSAGE(vfs, valid[i]);
		ocre_vfs_destroy(vfs);

		/* A bus belongs to a context */

		TEST_ASSERT_NULL_MESSAGE(ocre_vfs_create(LIST(valid[i]), NULL, NULL, NULL), valid[i]);
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_NULL_MESSAGE(ocre_vfs_create(LIST(invalid[i]), tmp_dir, NULL, NULL), invalid[i]);
	}

	TEST_ASSERT_FALSE(tmp_exists("buses"));
}

static void test_open(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st = {0};
	const struct ocre_vfs_mount *mount;
	const char *relative;

	ocre_vfs_find(vfs, "/client", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_path_stat(vfs, mount, "", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_SOCKET_STREAM, st.type);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_path_stat(vfs, mount, "x", &st));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, try_open(vfs, "/client/x", RW, false, &file));

	/* There is no server. Opening a client does not create anything. */

	for (int nonblock = 0; nonblock < 2; nonblock++) {
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(vfs, "/client", RW, nonblock, &file));
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(vfs, "/packet-client", RW, nonblock, &file));
	}

	TEST_ASSERT_FALSE(tmp_exists("buses"));

	for (int i = 0; i < 3; i++) {
		/* Only one server for each name, in all the containers */

		struct ocre_vfs_file *server = open_file(vfs, "/server");
		struct ocre_vfs_file *packet_server = open_file(other, "/packet-server");

		TEST_ASSERT_TRUE(server && packet_server);
		TEST_ASSERT_EQUAL_INT(-EADDRINUSE, try_open(vfs, "/server", RW, false, &file));
		TEST_ASSERT_EQUAL_INT(-EADDRINUSE, try_open(other, "/server", RW, true, &file));
		TEST_ASSERT_EQUAL_INT(-EADDRINUSE, try_open(vfs, "/packet-server", RW, false, &file));

		/* Clients that do not fit */

		TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, try_open(vfs, "/no-packet", RW, false, &file));
		TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, try_open(vfs, "/packet", RW, false, &file));
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(vfs, "/other-bus", RW, false, &file));

		/* A server is not a connection, and the other way round */

		char buffer[4];

		TEST_ASSERT_EQUAL_INT(-ENOTCONN, read_now(server, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(-ENOTCONN, write_now(server, "x", 1));
		TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(server, RW));
		TEST_ASSERT_EQUAL_INT(0, poll_now(server));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_accept(server, true, NULL, &file));

		struct ocre_vfs_file *client = open_file(other, "/client");

		TEST_ASSERT_NOT_NULL(client);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, poll_now(server));
		TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_accept(client, true, NULL, &file));
		TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_shutdown(client, 0));

		ocre_vfs_close(client);
		ocre_vfs_close(packet_server);
		ocre_vfs_close(server);
		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(other, "/client", RW, false, &file));
	}

	expect_no_files(tmp_dir);
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
}

static void test_contexts(void)
{
	char here_path[256], there_path[256];
	struct ocre_vfs_file *file;

	tmp_mkdir("here");
	tmp_mkdir("there");
	snprintf(here_path, sizeof(here_path), "%s", tmp_path("here"));
	snprintf(there_path, sizeof(there_path), "%s", tmp_path("there"));

	struct ocre_vfs *here = create_files(here_path);
	struct ocre_vfs *there = create_files(there_path);
	struct ocre_vfs_file *server_here = open_file(here, "/server");

	TEST_ASSERT_NOT_NULL(server_here);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(there, "/client", RW, false, &file));

	struct ocre_vfs_file *server_there = open_file(there, "/server");
	struct ocre_vfs_file *client = open_file(there, "/client");

	TEST_ASSERT_TRUE(server_there && client);
	TEST_ASSERT_NULL(accept_file(server_here));

	struct ocre_vfs_file *accepted = accept_file(server_there);

	TEST_ASSERT_NOT_NULL(accepted);
	ocre_vfs_close(accepted);
	ocre_vfs_close(client);
	ocre_vfs_close(server_here);
	ocre_vfs_close(server_there);
	ocre_vfs_destroy(here);
	ocre_vfs_destroy(there);
	expect_no_files(here_path);
	expect_no_files(there_path);
}

static void test_several_clients(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *client_vfs = create_files(tmp_dir);
	struct ocre_vfs_file *server = open_file(vfs, "/server");
	struct ocre_vfs_file *clients[10], *accepted[10];
	char text[16];

	TEST_ASSERT_NOT_NULL(server);

	for (int i = 0; i < 10; i++) {
		clients[i] = open_file(client_vfs, "/client");
		TEST_ASSERT_NOT_NULL(clients[i]);

		/* It does not have to wait for accept() */

		snprintf(text, sizeof(text), "hello %d", i);
		write_text(clients[i], text);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, poll_now(clients[i]));

		if (i % 2) {
			accepted[i - 1] = accept_file(server);
			accepted[i] = accept_file(server);
			TEST_ASSERT_TRUE(accepted[i - 1] && accepted[i]);
			TEST_ASSERT_NULL(accept_file(server));
		}
	}

	for (int i = 9; i >= 0; i--) {
		snprintf(text, sizeof(text), "hello %d", i);
		TEST_ASSERT_EQUAL_INT(RW, poll_now(accepted[i]));
		expect_text(accepted[i], text);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, poll_now(accepted[i]));
		TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(accepted[i], text, 1));
		snprintf(text, sizeof(text), "answer %d", i);
		write_text(accepted[i], text);
	}

	/* The server is not needed anymore for the clients that it accepted */

	ocre_vfs_close(server);

	for (int i = 0; i < 10; i++) {
		snprintf(text, sizeof(text), "answer %d", i);
		expect_text(clients[i], text);
		ocre_vfs_close(clients[i]);
		ocre_vfs_close(accepted[i]);
	}

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(client_vfs);
	expect_no_files(tmp_dir);
}

/* For poll() until something can be done, but not forever */

static int poll_until(struct ocre_vfs_file *file, int events)
{
	const int64_t end = ocre_vfs_now() + 5000000000;
	int result;

	while (!((result = poll_now(file)) & events) && ocre_vfs_now() < end) {
		usleep(1000);
	}

	return result;
}

static int open_client(void *arg)
{
	struct ocre_vfs_file *file;
	int rc = try_open(arg, "/client", RW, false, &file);

	if (!rc) {
		rc = (int)ocre_vfs_write(file, "waited", 6, 0, false, NULL);
		ocre_vfs_close(file);
	}

	return rc;
}

static void test_queue(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *client_vfs = create_files(tmp_dir);
	struct ocre_vfs_file *server = open_file(vfs, "/server");
	struct ocre_vfs_file *clients[QUEUE];
	struct ocre_vfs_file *next, *accepted;
	struct worker worker;
	char buffer[8];

	TEST_ASSERT_NOT_NULL(server);

	for (int i = 0; i < QUEUE; i++) {
		TEST_ASSERT_EQUAL_INT(0, try_open(client_vfs, "/client", RW, true, &clients[i]));
	}

	/* The next one can do something else until there is room */

	TEST_ASSERT_EQUAL_INT(0, try_open(client_vfs, "/client", RW, true, &next));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(next, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, write_now(next, "x", 1));
	TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(next, RW));
	TEST_ASSERT_EQUAL_INT(0, poll_now(next));

	accepted = accept_file(server);
	TEST_ASSERT_NOT_NULL(accepted);
	ocre_vfs_close(accepted);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, poll_until(next, ALL));
	write_text(next, "next");

	/* Another one waits in open() */

	worker_start(&worker, open_client, client_vfs);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	for (int i = 1; i < QUEUE; i++) {
		accepted = accept_file(server);
		TEST_ASSERT_NOT_NULL(accepted);
		ocre_vfs_close(accepted);
	}

	accepted = accept_file(server);
	TEST_ASSERT_NOT_NULL(accepted);
	expect_text(accepted, "next");
	ocre_vfs_close(accepted);
	ocre_vfs_close(next);
	TEST_ASSERT_EQUAL_INT(6, worker_join(&worker));

	/* This client is already closed, but what it wrote is not lost */

	accepted = accept_file(server);
	TEST_ASSERT_NOT_NULL(accepted);
	expect_text(accepted, "waited");
	TEST_ASSERT_EQUAL_INT(0, read_now(accepted, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(accepted, "x", 1));
	ocre_vfs_close(accepted);

	for (int i = 0; i < QUEUE; i++) {
		ocre_vfs_close(clients[i]);
	}

	/* The server ends with a full queue */

	for (int i = 0; i < QUEUE; i++) {
		clients[i] = open_file(client_vfs, "/client");
		TEST_ASSERT_NOT_NULL(clients[i]);
	}

	write_text(clients[0], "lost");
	TEST_ASSERT_EQUAL_INT(0, try_open(client_vfs, "/client", RW, true, &next));
	worker_start(&worker, open_client, client_vfs);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_close(server);
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(ALL, poll_until(next, ALL));
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, read_now(next, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, write_now(next, "x", 1));
	ocre_vfs_close(next);

	for (int i = 0; i < QUEUE; i++) {
		TEST_ASSERT_EQUAL_INT(ALL, poll_now(clients[i]));
		TEST_ASSERT_EQUAL_INT(-ECONNRESET, read_now(clients[i], buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(0, read_now(clients[i], buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(clients[i], "x", 1));
		ocre_vfs_close(clients[i]);
	}

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(client_vfs);
	expect_no_files(tmp_dir);
}

/* Who is still there gets what is left, and knows if the other side did not read everything */

static void test_end(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	char buffer[8];

	for (int i = 0; i < 8; i++) {
		const bool packet = i & 1;
		struct pair pair = connect_pair(vfs, packet);
		struct ocre_vfs_file *first = i & 2 ? pair.accepted : pair.client;
		struct ocre_vfs_file *second = i & 2 ? pair.client : pair.accepted;

		write_text(first, "rest");
		write_text(second, "read");

		if (i & 4) {
			expect_text(first, "read");
		}

		ocre_vfs_close(first);
		TEST_ASSERT_EQUAL_INT(ALL, poll_now(second));

		if (i & 2) {
			/* Writing first does not change what the next read tells */

			TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(second, "x", 1));
		}

		expect_text(second, "rest");
		TEST_ASSERT_EQUAL_INT(ALL, poll_now(second));

		if (!(i & 4)) {
			TEST_ASSERT_EQUAL_INT(-ECONNRESET, read_now(second, buffer, sizeof(buffer)));
		}

		TEST_ASSERT_EQUAL_INT(0, read_now(second, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(0, read_now(second, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(second, "x", 1));
		ocre_vfs_close(second);
		ocre_vfs_close(pair.server);
	}

	ocre_vfs_destroy(vfs);
}

static void fill(struct ocre_vfs_file *file)
{
	static char data[SIZE];

	while (write_now(file, data, sizeof(data)) > 0) {
	}
}

/* Without room in the buffer. A write fails at once, so poll() must not wait for the other side. */

static void test_shutdown_full(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);

	for (int packet = 0; packet < 2; packet++) {
		struct pair pair = connect_pair(vfs, packet);

		fill(pair.client);
		TEST_ASSERT_EQUAL_INT(0, poll_now(pair.client));
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(pair.client, OCRE_VFS_WRITE));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(pair.client, "x", 1));
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, poll_now(pair.client));
		ocre_vfs_close(pair.client);
		ocre_vfs_close(pair.accepted);
		ocre_vfs_close(pair.server);

		/* Now it is the other side that does not want to read more */

		int expected = OCRE_VFS_WRITE;
		int64_t timeout = OCRE_VFS_FOREVER;

		pair = connect_pair(vfs, packet);
		fill(pair.client);
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(pair.client, &timeout));
#ifndef STREAM_IN_MEMORY
		/* The kernel does not wake it up, so it has to look again. With packets, it does not even tell it. */

		TEST_ASSERT_TRUE(timeout <= 1000000000);
		expected = packet ? 0 : expected;
#endif
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(pair.accepted, OCRE_VFS_READ));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(pair.client, "x", 1));
		TEST_ASSERT_EQUAL_INT(expected, poll_now(pair.client));
		ocre_vfs_close(pair.client);
		ocre_vfs_close(pair.accepted);
		ocre_vfs_close(pair.server);
	}

	ocre_vfs_destroy(vfs);
}

static void test_shutdown(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	char buffer[8];

	for (int packet = 0; packet < 2; packet++) {
		struct pair pair = connect_pair(vfs, packet);

		/* Only one direction ends. This is how a client says that its question is complete. */

		write_text(pair.client, "ask");
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(pair.client, OCRE_VFS_WRITE));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(pair.client, "x", 1));
		TEST_ASSERT_EQUAL_INT(RW, poll_now(pair.accepted));
		expect_text(pair.accepted, "ask");
		TEST_ASSERT_EQUAL_INT(RW, poll_now(pair.accepted));
		TEST_ASSERT_EQUAL_INT(0, read_now(pair.accepted, buffer, sizeof(buffer)));
		write_text(pair.accepted, "answer");
		expect_text(pair.client, "answer");
		TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(pair.client, buffer, sizeof(buffer)));

		/* And now the other one */

		write_text(pair.accepted, "late");
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(pair.client, OCRE_VFS_READ));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(pair.accepted, "x", 1));
		TEST_ASSERT_EQUAL_INT(ALL, poll_now(pair.accepted));
		TEST_ASSERT_EQUAL_INT(ALL, poll_now(pair.client));
		expect_text(pair.client, "late");
		TEST_ASSERT_EQUAL_INT(0, read_now(pair.client, buffer, sizeof(buffer)));

		ocre_vfs_close(pair.client);
		ocre_vfs_close(pair.accepted);
		ocre_vfs_close(pair.server);

		pair = connect_pair(vfs, packet);
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(pair.accepted, RW));
		TEST_ASSERT_EQUAL_INT(0, read_now(pair.client, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(pair.client, "x", 1));
		ocre_vfs_close(pair.client);
		ocre_vfs_close(pair.accepted);
		ocre_vfs_close(pair.server);
	}

	ocre_vfs_destroy(vfs);
}

static void test_packets(void)
{
	static unsigned char packet[SIZE + 1], buffer[SIZE + 1];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct pair pair = connect_pair(vfs, true);

	/* Each size, with another one behind it if there is room */

	for (size_t size = 1; size <= SIZE; size++) {
		memset(packet, (int)size, size);
		TEST_ASSERT_EQUAL_INT(size, write_now(pair.client, packet, size));

		const bool has_second = write_now(pair.client, "second", 6) == 6;

		TEST_ASSERT_TRUE(has_second || size > SIZE - 16);

		/* If the buffer is too small, nothing is lost */

		if (size > 1) {
			TEST_ASSERT_EQUAL_INT(-EMSGSIZE, read_now(pair.accepted, buffer, size - 1));
		}

		memset(buffer, 0, sizeof(buffer));
		TEST_ASSERT_EQUAL_INT(size, read_now(pair.accepted, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_MEMORY(packet, buffer, size);

		if (has_second) {
			TEST_ASSERT_EQUAL_INT(6, read_now(pair.accepted, buffer, 6));
			TEST_ASSERT_EQUAL_MEMORY("second", buffer, 6);
		}

		TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(pair.accepted, buffer, sizeof(buffer)));
	}

	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, write_now(pair.client, packet, SIZE + 1));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(pair.accepted, buffer, sizeof(buffer)));

	/* When it is full, a packet is never cut */

	int count = 0;

	while (write_now(pair.accepted, packet, 100) == 100) {
		count++;
	}

	TEST_ASSERT_GREATER_THAN_INT(1, count);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, write_now(pair.accepted, packet, 100));
	TEST_ASSERT_EQUAL_INT(0, poll_now(pair.accepted));

	while (count--) {
		TEST_ASSERT_EQUAL_INT(100, read_now(pair.client, buffer, sizeof(buffer)));
	}

	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(pair.client, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, poll_now(pair.accepted));

	ocre_vfs_close(pair.client);
	ocre_vfs_close(pair.accepted);
	ocre_vfs_close(pair.server);
	ocre_vfs_destroy(vfs);
}

/* Data that shows if something is missing, there twice, or in another order */

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define TOTAL	 40000
#define TOGETHER 1 /* How many connections there are at the same time. Each one needs four stacks. */
#else
#define TOTAL	 400000
#define TOGETHER COUNT
#endif

static unsigned char get_byte(uint32_t position, uint32_t seed)
{
	const uint32_t value = (position / 4 + seed) * UINT32_C(2654435761);

	return (unsigned char)(value >> (position % 4 * 8));
}

struct transfer {
	struct ocre_vfs_file *file;
	uint32_t seed;
	bool packet;
	bool slow;
	uint32_t total; /* What write() said, or what was correct */
	int result;	/* Of the last operation */
};

/* Different each time, also larger than the buffers if these are no packets */

static size_t next_size(uint32_t *random, bool packet)
{
	*random = *random * 1103515245 + 12345;

	return 1 + (*random >> 8) % (packet ? SIZE : 3 * SIZE);
}

static int send_data(void *arg)
{
	struct transfer *transfer = arg;
	unsigned char buffer[3 * SIZE];
	uint32_t random = transfer->seed;

	while (transfer->total < TOTAL) {
		const size_t size = next_size(&random, transfer->packet);

		for (size_t i = 0; i < size; i++) {
			buffer[i] = get_byte(transfer->total + i, transfer->seed);
		}

		if (transfer->slow && !(random >> 16 & 7)) {
			usleep(200);
		}

		transfer->result = (int)ocre_vfs_write(transfer->file, buffer, size, 0, false, NULL);
		if (transfer->result <= 0 || (transfer->packet && transfer->result != (int)size)) {
			return -1;
		}

		transfer->total += transfer->result;
	}

	return ocre_vfs_shutdown(transfer->file, OCRE_VFS_WRITE);
}

static int receive_data(void *arg)
{
	struct transfer *transfer = arg;
	unsigned char buffer[3 * SIZE];
	uint32_t random = transfer->seed;
	uint32_t sizes = transfer->seed; /* The same as in send_data() */

	for (;;) {
		const size_t size = transfer->packet ? SIZE : next_size(&random, false);

		if (transfer->slow && !(next_size(&random, false) & 7)) {
			usleep(200);
		}

		transfer->result = (int)ocre_vfs_read(transfer->file, buffer, size, 0, false, NULL);
		if (transfer->result <= 0) {
			return transfer->result;
		}

		if (transfer->packet && transfer->result != (int)next_size(&sizes, true)) {
			return 1;
		}

		for (int i = 0; i < transfer->result; i++) {
			if (buffer[i] != get_byte(transfer->total + i, transfer->seed)) {
				return 2;
			}
		}

		transfer->total += transfer->result;
	}
}

static void test_nothing_is_lost(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *client_vfs = create_files(tmp_dir);

	/* With packets or without, and with a slow reader, a slow writer, or both. The threads of all the connections
	 * run at once, or on a board only the ones of one connection.
	 */

	enum {
		COUNT = 8
	};
	struct ocre_vfs_file *servers[2] = {open_file(vfs, "/server"), open_file(vfs, "/packet-server")};
	struct ocre_vfs_file *files[COUNT][2];
	struct transfer transfers[COUNT][4];
	struct worker workers[COUNT][4];

	TEST_ASSERT_TRUE(servers[0] && servers[1]);

	for (int first = 0; first < COUNT; first += TOGETHER) {
		for (int i = first; i < first + TOGETHER; i++) {
			const bool packet = i & 1;

			files[i][0] = open_file(client_vfs, packet ? "/packet-client" : "/client");
			files[i][1] = accept_file(servers[packet]);
			TEST_ASSERT_TRUE(files[i][0] && files[i][1]);

			for (int j = 0; j < 4; j++) {
				/* 0 and 1 are one direction, and 2 and 3 the other one */

				transfers[i][j] = (struct transfer){
					.file = files[i][j == 1 || j == 2],
					.seed = 1 + i * 2 + j / 2,
					.packet = packet,
					.slow = j & 1 ? i & 2 : i & 4,
				};
				worker_start(&workers[i][j], j & 1 ? receive_data : send_data, &transfers[i][j]);
			}
		}

		for (int i = first; i < first + TOGETHER; i++) {
			for (int j = 0; j < 4; j++) {
				TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[i][j]));
			}

			TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TOTAL, transfers[i][0].total);
			TEST_ASSERT_EQUAL_UINT32(transfers[i][0].total, transfers[i][1].total);
			TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TOTAL, transfers[i][2].total);
			TEST_ASSERT_EQUAL_UINT32(transfers[i][2].total, transfers[i][3].total);
			ocre_vfs_close(files[i][0]);
			ocre_vfs_close(files[i][1]);
		}
	}

	ocre_vfs_close(servers[0]);
	ocre_vfs_close(servers[1]);
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(client_vfs);
}

static int read_one(void *file)
{
	char buffer[SIZE];

	return (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
}

static int write_one(void *file)
{
	return (int)ocre_vfs_write(file, "x", 1, 0, false, NULL);
}

static int accept_one(void *server)
{
	struct ocre_vfs_file *file;
	int rc = ocre_vfs_accept(server, false, NULL, &file);

	if (!rc) {
		ocre_vfs_close(file);
	}

	return rc;
}

/* If who waits is not woken up, the test does not end: the unit tests build the core without the wait of one second
 * after which it looks again by itself.
 */

static void test_wake_up(void)
{
	static char data[SIZE];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *client_vfs = create_files(tmp_dir);
	struct ocre_vfs_file *server = open_file(vfs, "/server");
	struct worker worker;

	TEST_ASSERT_NOT_NULL(server);

	for (int i = 0; i < 5; i++) {
		/* accept() */

		worker_start(&worker, accept_one, server);
		TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

		struct ocre_vfs_file *client = open_file(client_vfs, "/client");

		TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
		ocre_vfs_close(client);

		/* read(), because of data and because of the end */

		client = open_file(client_vfs, "/client");
		struct ocre_vfs_file *accepted = accept_file(server);

		TEST_ASSERT_TRUE(client && accepted);

		for (int end = 0; end < 2; end++) {
			worker_start(&worker, read_one, client);
			TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

			if (end) {
				TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(accepted, OCRE_VFS_WRITE));
			} else {
				write_text(accepted, "abc");
			}

			TEST_ASSERT_EQUAL_INT(end ? 0 : 3, worker_join(&worker));
		}

		/* write(), because of room and because of the end */

		for (int end = 0; end < 2; end++) {
			while (write_now(client, data, sizeof(data)) > 0) {
			}

			worker_start(&worker, write_one, client);
			TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

			if (end) {
				ocre_vfs_close(accepted);
			} else {
				while (read_now(accepted, data, sizeof(data)) > 0) {
				}
			}

			TEST_ASSERT_EQUAL_INT(end ? -EPIPE : 1, worker_join(&worker));
		}

		ocre_vfs_close(client);
	}

	ocre_vfs_close(server);
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(client_vfs);
}

/* Each allocation fails once. After that, everything works, and no client is lost. */

static void test_no_memory(void)
{
	static const char *const paths[] = {"/server", "/client"};
	bool failed = true;

	for (int n = 1; failed; n++) {
		TEST_ASSERT_LESS_THAN_INT(100, n);
		fail_alloc_start(n);
		struct ocre_vfs *vfs = create_files(tmp_dir);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed, !vfs);
		ocre_vfs_destroy(vfs);
	}

	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *server = NULL;
	struct ocre_vfs_file *file;

	for (int i = 0; i < 2; i++) {
		failed = true;

		for (int n = 1; failed; n++) {
			TEST_ASSERT_LESS_THAN_INT(100, n);
			fail_alloc_start(n);
			const int rc = try_open(vfs, paths[i], RW, false, &file);
			failed = fail_alloc_stop();

			/* On Linux, it also works if only the leftovers of others cannot be removed */

			TEST_ASSERT_TRUE(!rc || (failed && rc == -ENOMEM));

			if (failed && !rc) {
				ocre_vfs_close(file);

				if (i == 1) {
					ocre_vfs_close(accept_file(server));
				}
			}
		}

		if (i == 0) {
			server = file;
		}
	}

	struct ocre_vfs_file *client = file;
	struct ocre_vfs_file *accepted = NULL;
	int failures = 0;

	write_text(client, "still here");

	while (!accepted) {
		TEST_ASSERT_LESS_THAN_INT(100, failures);
		fail_alloc_start(failures + 1);
		const int rc = ocre_vfs_accept(server, true, NULL, &accepted);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -ENOMEM : 0, rc);
		accepted = rc ? NULL : accepted;
		failures += failed;
	}

	TEST_ASSERT_GREATER_THAN_INT(2, failures);
	expect_text(accepted, "still here");
	ocre_vfs_close(client);
	ocre_vfs_close(accepted);
	ocre_vfs_close(server);
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

/* Several containers start and end at the same time. At any time, there is at most one server, and each client gets its
 * answer or an error. */

static int servers_open; /* Atomic, as the next ones */
static int answers;
static bool stop_servers;

static int run_servers(void *arg)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	int result = 0;

	while (!result && !__atomic_load_n(&stop_servers, __ATOMIC_SEQ_CST)) {
		struct ocre_vfs_file *server;
		const int rc = try_open(vfs, "/server", RW, false, &server);

		if (rc) {
			result = rc == -EADDRINUSE ? 0 : rc;
			usleep(100);
			continue;
		}

		if (__atomic_add_fetch(&servers_open, 1, __ATOMIC_SEQ_CST) != 1) {
			result = 1;
		}

		for (int i = 0; i < 20; i++) {
			struct ocre_vfs_file *client = accept_file(server);

			if (client) {
				ocre_vfs_write(client, "x", 1, 0, false, NULL);
				ocre_vfs_close(client);
			}

			usleep(50);
		}

		__atomic_sub_fetch(&servers_open, 1, __ATOMIC_SEQ_CST);
		ocre_vfs_close(server);
	}

	ocre_vfs_destroy(vfs);

	return result;
}

static int run_clients(void *arg)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	int result = 0;

	for (int i = 0; !result && i < 1000; i++) {
		struct ocre_vfs_file *file;
		int rc = try_open(vfs, "/client", RW, false, &file);

		if (rc) {
			result = rc == -ECONNREFUSED ? 0 : rc;
			usleep(100);
			continue;
		}

		rc = read_one(file);

		if (rc == 1) {
			__atomic_add_fetch(&answers, 1, __ATOMIC_SEQ_CST);
			rc = read_one(file);
		} else if (!rc) {
			result = 2;
		}

		result = rc && rc != -ECONNRESET ? 3 : result;
		ocre_vfs_close(file);
	}

	ocre_vfs_destroy(vfs);

	return result;
}

static void test_many_servers(void)
{
	struct worker servers[3], clients[3];

	__atomic_store_n(&stop_servers, false, __ATOMIC_SEQ_CST);
	__atomic_store_n(&answers, 0, __ATOMIC_SEQ_CST);

	for (int i = 0; i < 3; i++) {
		worker_start(&servers[i], run_servers, NULL);
		worker_start(&clients[i], run_clients, NULL);
	}

	int results[6];

	for (int i = 0; i < 3; i++) {
		results[i] = worker_join(&clients[i]);
	}

	__atomic_store_n(&stop_servers, true, __ATOMIC_SEQ_CST);

	for (int i = 0; i < 3; i++) {
		results[3 + i] = worker_join(&servers[i]);
	}

	for (int i = 0; i < 6; i++) {
		TEST_ASSERT_EQUAL_INT(0, results[i]);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, __atomic_load_n(&answers, __ATOMIC_SEQ_CST));
	expect_no_files(tmp_dir);
}

#ifndef STREAM_IN_MEMORY

/* Between two containers there are processes, which can end or be stopped at any time */

/* What the other process does: connects, and then sends until it is killed. As a client, it is not needed that somebody
 * listens to it. */

static int run_process(char **args)
{
	const bool is_server = !strcmp(args[3], "server");
	const int ready = atoi(args[2]);
	struct ocre_vfs *vfs = create_files(args[1]);
	struct ocre_vfs_file *server = vfs && is_server ? open_file(vfs, "/server") : NULL;
	struct ocre_vfs_file *file = NULL;

	if (server) {
		(void)!write(ready, "x", 1);
		ocre_vfs_accept(server, false, NULL, &file);
	} else if (vfs && !is_server) {
		file = open_file(vfs, "/client");
		(void)!write(ready, "x", 1);
	}

	if (file) {
		struct transfer transfer = {.file = file, .seed = 7};

		send_data(&transfer);
		pause();
	}

	return 1;
}

/* The process runs this program again. A copy made by fork() alone would believe that it has the thread that waits for
 * the files of the drivers, if this process has it, or if the thread is just ending. */

static pid_t start_process(const char *role)
{
	int pipes[2];
	char fd[12];
	char byte;

	TEST_ASSERT_EQUAL_INT(0, pipe(pipes));
	snprintf(fd, sizeof(fd), "%d", pipes[1]);

	pid_t pid = fork();
	if (!pid) {
		execl("/proc/self/exe", "other", tmp_dir, fd, role, NULL);
		_exit(1);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, pid);
	other_process = pid;
	close(pipes[1]);
	TEST_ASSERT_EQUAL_INT(1, read(pipes[0], &byte, 1));
	close(pipes[0]);

	return pid;
}

static void end_process(pid_t pid)
{
	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, NULL, 0));
	other_process = 0;
}

static void test_killed_process(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file;

	/* The server. What it left does not stop anybody, and it is removed. */

	for (int i = 0; i < 3; i++) {
		pid_t pid = start_process("server");
		struct ocre_vfs_file *client = i ? open_file(vfs, "/client") : NULL;

		TEST_ASSERT_EQUAL_INT(-EADDRINUSE, try_open(vfs, "/server", RW, false, &file));

		if (client) {
			/* It stops in the middle, but everything before is there */

			unsigned char buffer[1000];
			uint32_t total = 0;
			int rc;

			while (total < 100000) {
				rc = (int)ocre_vfs_read(client, buffer, sizeof(buffer), 0, false, NULL);
				TEST_ASSERT_GREATER_THAN_INT(0, rc);
				for (int j = 0; j < rc; j++) {
					TEST_ASSERT_EQUAL_HEX8(get_byte(total++, 7), buffer[j]);
				}
			}

			if (i == 2) {
				write_text(client, "not read");
			}

			end_process(pid);

			while ((rc = (int)read_now(client, buffer, sizeof(buffer))) > 0) {
				for (int j = 0; j < rc; j++) {
					TEST_ASSERT_EQUAL_HEX8(get_byte(total++, 7), buffer[j]);
				}
			}

			TEST_ASSERT_EQUAL_INT(i == 2 ? -ECONNRESET : 0, rc);
			TEST_ASSERT_EQUAL_INT(0, read_now(client, buffer, sizeof(buffer)));
			TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(client, "x", 1));
			ocre_vfs_close(client);
		} else {
			end_process(pid);
		}

		TEST_ASSERT_EQUAL_INT(-ECONNREFUSED, try_open(vfs, "/client", RW, false, &file));

		if (i == 1) {
			TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/server", RW, false, &file));
			ocre_vfs_close(file);
		}

		expect_no_files(tmp_dir);
	}

	/* A client, before the server accepts it */

	struct ocre_vfs_file *server = open_file(vfs, "/server");
	TEST_ASSERT_NOT_NULL(server);
	end_process(start_process("client"));

	struct ocre_vfs_file *accepted = accept_file(server);
	TEST_ASSERT_NOT_NULL(accepted);
	struct transfer transfer = {.file = accepted, .seed = 7};
	TEST_ASSERT_EQUAL_INT(0, receive_data(&transfer));
	ocre_vfs_close(accepted);
	ocre_vfs_close(server);
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

/* As a container that is paused */

static void test_stopped_process(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	pid_t pid = start_process("server");
	struct ocre_vfs_file *clients[QUEUE + 2];
	struct ocre_vfs_file *file;
	int status;
	int connected = 0;

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGSTOP));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, WUNTRACED));
	TEST_ASSERT_TRUE(WIFSTOPPED(status));

	/* It is still the server, and has a queue */

	TEST_ASSERT_EQUAL_INT(-EADDRINUSE, try_open(vfs, "/server", RW, false, &file));

	for (int i = 0; i < QUEUE + 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/client", RW, true, &clients[i]));
		connected += write_now(clients[i], "x", 1) == 1;
	}

	TEST_ASSERT_EQUAL_INT(QUEUE, connected);
	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGCONT));

	/* This one only accepts the first client */

	struct transfer transfer = {.file = clients[0], .seed = 7};
	TEST_ASSERT_EQUAL_INT(0, receive_data(&transfer));
	TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TOTAL, transfer.total);

	for (int i = 0; i < QUEUE + 2; i++) {
		ocre_vfs_close(clients[i]);
	}

	ocre_vfs_destroy(vfs);
	end_process(pid);
}

/* A path of a socket can only have 107 characters */

static void test_long_directory(void)
{
	char path[800];

	snprintf(path, sizeof(path), "%s", tmp_dir);

	for (int i = 0; i < 4; i++) {
		strcat(path, "/" NAME_64 NAME_64);
		TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0700));
	}

	struct ocre_vfs *vfs = create_files(path);
	const int fds = count_open_fds();
	struct pair pair = connect_pair(vfs, false);

	write_text(pair.client, "far away");
	expect_text(pair.accepted, "far away");
	ocre_vfs_close(pair.client);
	ocre_vfs_close(pair.accepted);
	ocre_vfs_close(pair.server);
	TEST_ASSERT_LESS_OR_EQUAL_INT(fds + 2, count_open_fds()); /* The thread that watches can stay */
	ocre_vfs_destroy(vfs);
	expect_no_files(path);
}

/* Waiting for room in the queue does not use the processor: each time, the client waits longer */

static void test_wait_for_queue(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *server = open_file(vfs, "/server");
	struct ocre_vfs_file *clients[QUEUE + 1];
	int64_t timeout = 0, last = 0;
	int count = 0;

	TEST_ASSERT_NOT_NULL(server);

	for (int i = 0; i < QUEUE + 1; i++) {
		TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/client", RW, true, &clients[i]));
	}

	const int64_t end = ocre_vfs_now() + 1500000000;

	while (ocre_vfs_now() < end) {
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(clients[QUEUE], &timeout));
		TEST_ASSERT_LESS_OR_EQUAL_INT64(1000000000, timeout);
		last = timeout > last ? timeout : last;
		usleep(timeout / 1000 + 1);
		count++;
	}

	TEST_ASSERT_LESS_THAN_INT(20, count);
	TEST_ASSERT_GREATER_THAN_INT64(500000000, last);

	for (int i = 0; i < QUEUE + 1; i++) {
		ocre_vfs_close(clients[i]);
	}

	ocre_vfs_close(server);
	ocre_vfs_destroy(vfs);
}

#endif

#ifdef STREAM_IN_MEMORY
int main(void)
{
#else
int main(int argc, char **argv)
{
	if (argc > 1) {
		return run_process(argv);
	}
#endif

	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_open);
	RUN_TEST(test_contexts);
	RUN_TEST(test_several_clients);
	RUN_TEST(test_queue);
	RUN_TEST(test_end);
	RUN_TEST(test_shutdown);
	RUN_TEST(test_shutdown_full);
	RUN_TEST(test_packets);
	RUN_TEST(test_nothing_is_lost);
	RUN_TEST(test_wake_up);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_many_servers);
#ifndef STREAM_IN_MEMORY
	RUN_TEST(test_killed_process);
	RUN_TEST(test_stopped_process);
	RUN_TEST(test_long_directory);
	RUN_TEST(test_wait_for_queue);
#endif

	return UNITY_END();
}
