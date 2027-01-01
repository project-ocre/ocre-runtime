/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver pipe, with several containers. There are two programs: one with the way for Linux, and one with
 * PIPE_IN_MEMORY for the other systems. Both have to behave in the same way.
 */

#define _GNU_SOURCE

/* The boards only have this way */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define PIPE_IN_MEMORY
#endif

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PIPE_IN_MEMORY
#include <sys/file.h>
#include <sys/resource.h>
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

#define SIZE	  CONFIG_OCRE_VFS_STREAM_SIZE

#define R	  OCRE_VFS_READ
#define W	  OCRE_VFS_WRITE
#define RW	  (R | W)
#define ALL	  (RW | OCRE_VFS_HANGUP)

#ifndef PIPE_IN_MEMORY
static pid_t other_process; /* Of the test that runs now */

static bool slow_join; /* Atomic. The second side needs more time for its last step, the mark that it is there */

int __real_fchmod(int fd, mode_t mode);

int __wrap_fchmod(int fd, mode_t mode)
{
	if (__atomic_load_n(&slow_join, __ATOMIC_SEQ_CST)) {
		usleep(2000);
	}

	return __real_fchmod(fd, mode);
}

/* What happens just before the driver asks the system, and just after it */
static __thread void (*before_poll)(void);
static __thread void (*after_poll)(void);

int __real_poll(struct pollfd *fds, nfds_t count, int timeout);

int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	void (*const function)(void) = before_poll;

	before_poll = NULL;

	if (function) {
		function();
	}

	void (*const last_function)(void) = after_poll;
	const int rc = __real_poll(fds, count, timeout);

	after_poll = NULL;

	if (last_function) {
		last_function();
	}

	return rc;
}
#endif

void setUp(void)
{
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();
#ifndef PIPE_IN_MEMORY
	__atomic_store_n(&slow_join, false, __ATOMIC_SEQ_CST);

	if (other_process > 0) {
		kill(other_process, SIGKILL);
		waitpid(other_process, NULL, 0);
		other_process = 0;
	}
#endif

	tmp_dir_remove();
}

/* The files of a container, without a container */

static struct ocre_vfs *create_files(const char *workdir)
{
	struct ocre_vfs *vfs = ocre_vfs_create(LIST("/a=pipe,name=a", "/b=pipe,name=b", "/packet=pipe,name=a,packet",
						    "/ro=pipe,name=a,ro", "/wo=pipe,name=a,wo",
						    "/other-bus=pipe,name=a,bus=other", "/server=stream,name=a,server"),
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

static void expect_read(int result, struct ocre_vfs_file *file)
{
	char buffer[8];

	TEST_ASSERT_EQUAL_INT(result, read_now(file, buffer, sizeof(buffer)));
}

/* After the other side has left, and everything was read */

static void expect_end(struct ocre_vfs_file *file)
{
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(file));
	expect_read(0, file);
	expect_read(0, file);
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(file, "x", 1));
}

/* Nothing stays in the directory of the bus */

static void expect_no_files(const char *workdir)
{
#ifndef PIPE_IN_MEMORY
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
		"/x=pipe,name=a",
		"/x=pipe,name=a.b_c-0,bus=default,packet",
		"/x=pipe,name=a,ro",
		"/x=pipe,name=" NAME_64 ",bus=" NAME_64 ",wo,packet",
	};
	static const char *const invalid[] = {
		"/x=pipe",
		"/x=pipe,ro",
		"/x=pipe,name=",
		"/x=pipe,name=Upper",
		"/x=pipe,name=.a",
		"/x=pipe,name=a/b",
		"/x=pipe,name=" NAME_64 "4",
		"/x=pipe,name=a,bus=",
		"/x=pipe,name=a,bus=../default",
		"/x=pipe,name=a,server",
		"/x=pipe,name=a,packet=1",
		"/x=pipe,name=a,ro=1",
		"/x=pipe,name=a,wo=1",
		"/x=pipe,name=a,ro,wo",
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
	struct ocre_vfs_file *file, *different[3];
	struct ocre_vfs_stat st = {0};
	const struct ocre_vfs_mount *mount;
	const char *relative;

	ocre_vfs_find(vfs, "/a", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_path_stat(vfs, mount, "", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_SOCKET_STREAM, st.type);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, try_open(vfs, "/a/x", RW, false, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, try_open(vfs, "/ro", RW, false, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, try_open(vfs, "/ro", W, false, &file));
	TEST_ASSERT_EQUAL_INT(-EACCES, try_open(vfs, "/wo", R, false, &file));

	for (int i = 0; i < 3; i++) {
		struct ocre_vfs_file *first = open_file(vfs, "/a");

		TEST_ASSERT_NOT_NULL(first);
		TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, try_open(vfs, "/packet", RW, false, &file));

		/* These are not the same pipe */

		different[0] = open_file(vfs, "/b");
		different[1] = open_file(vfs, "/other-bus");
		different[2] = open_file(vfs, "/server");

		struct ocre_vfs_file *second = open_file(i % 2 ? vfs : other, "/a");

		TEST_ASSERT_TRUE(different[0] && different[1] && different[2] && second);

		/* The errors before do not count. Now it is complete. */

		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(vfs, "/a", RW, false, &file));
		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(other, "/a", RW, true, &file));
		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(other, "/ro", R, true, &file));
		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(other, "/packet", RW, false, &file));
		TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_shutdown(first, 0));
		TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_accept(first, true, NULL, &file));

		write_text(first, "one");
		write_text(second, "two");

		for (int j = 0; j < 2; j++) {
			expect_read(-EAGAIN, different[j]);
		}

		TEST_ASSERT_EQUAL_INT(RW, poll_now(first));
		TEST_ASSERT_EQUAL_INT(RW, poll_now(second));
		expect_text(first, "two");
		expect_text(second, "one");
		TEST_ASSERT_EQUAL_INT(W, poll_now(first));
		TEST_ASSERT_EQUAL_INT(W, poll_now(second));

		for (int j = 0; j < 3; j++) {
			ocre_vfs_close(different[j]);
		}

		ocre_vfs_close(i ? first : second);
		ocre_vfs_close(i ? second : first);
	}

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
}

/* What the first side writes waits for the second one */

static void test_first_side(void)
{
	static char data[2 * SIZE];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);

	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *first = open_file(vfs, "/a");
		size_t written = 0, received = 0;
		ssize_t size;

		TEST_ASSERT_NOT_NULL(first);
		TEST_ASSERT_EQUAL_INT(W, poll_now(first));
		expect_read(-EAGAIN, first);
		write_text(first, "early");
		written += 5;

		while ((size = write_now(first, data, sizeof(data))) > 0) {
			written += size;
		}

		TEST_ASSERT_EQUAL_INT(-EAGAIN, size);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(SIZE, written);
		TEST_ASSERT_EQUAL_INT(0, poll_now(first));
		expect_read(-EAGAIN, first);

		struct ocre_vfs_file *second = open_file(other, "/a");

		TEST_ASSERT_NOT_NULL(second);

		if (i) {
			/* It leaves without reading */

			ocre_vfs_close(second);
			expect_end(first);
			ocre_vfs_close(first);
			continue;
		}

		char start[5];

		TEST_ASSERT_EQUAL_INT(5, read_now(second, start, 5));
		TEST_ASSERT_EQUAL_MEMORY("early", start, 5);
		received += 5;

		while ((size = read_now(second, data, 700)) > 0) {
			received += size;
		}

		TEST_ASSERT_EQUAL_INT(-EAGAIN, size);
		TEST_ASSERT_EQUAL_INT(written, received);
		TEST_ASSERT_EQUAL_INT(W, poll_now(first));
		write_text(second, "answer");
		TEST_ASSERT_EQUAL_INT(RW, poll_now(first));
		expect_text(first, "answer");
		ocre_vfs_close(first);
		expect_end(second);
		ocre_vfs_close(second);
	}

	/* If it leaves before, its data is lost. The next one is alone. */

	struct ocre_vfs_file *first = open_file(vfs, "/a");

	write_text(first, "lost");
	ocre_vfs_close(first);
	first = open_file(other, "/a");
	expect_read(-EAGAIN, first);
	TEST_ASSERT_EQUAL_INT(W, poll_now(first));

	/* The same if it has ended writing */

	write_text(first, "lost");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(first, W));
	ocre_vfs_close(first);
	first = open_file(vfs, "/a");
	expect_read(-EAGAIN, first);
	ocre_vfs_close(first);

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
	expect_no_files(tmp_dir);
}

/* One side leaves and comes again, while the other one still has the old pipe */

static void test_restart(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);
	struct ocre_vfs_file *file;

	for (int i = 0; i < 4; i++) {
		struct ocre_vfs_file *first = open_file(vfs, "/a");
		struct ocre_vfs_file *second = open_file(other, "/a");
		struct ocre_vfs_file *stays = i & 1 ? first : second;
		struct ocre_vfs_file *leaves = i & 1 ? second : first;

		TEST_ASSERT_TRUE(first && second);
		write_text(leaves, "old");
		write_text(stays, "not read");
		ocre_vfs_close(leaves);

		struct ocre_vfs_file *again = open_file(other, "/a");

		TEST_ASSERT_NOT_NULL(again);
		write_text(again, "new");

		if (i & 2) {
			/* The old pipe still has the rest */

			expect_text(stays, "old");
			expect_end(stays);
		}

		ocre_vfs_close(stays);

		struct ocre_vfs_file *next = open_file(vfs, "/a");

		TEST_ASSERT_NOT_NULL(next);
		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(vfs, "/a", RW, false, &file));
		expect_text(next, "new");
		write_text(next, "answer");
		expect_text(again, "answer");
		ocre_vfs_close(next);
		expect_end(again);
		ocre_vfs_close(again);
	}

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
	expect_no_files(tmp_dir);
}

/* A direction that one side did not open has ended for the other one */

static void test_one_direction(void)
{
	static const struct {
		const char *path;
		int flags;
	} sides[] = {{"/a", RW}, {"/a", R}, {"/a", W}, {"/ro", R}, {"/wo", W}};
	const int count = sizeof(sides) / sizeof(sides[0]);
	struct ocre_vfs *vfs = create_files(tmp_dir);

	for (int i = 0; i < count * count; i++) {
		struct ocre_vfs_file *files[2];
		const int flags[2] = {sides[i / count].flags, sides[i % count].flags};
		char message[32];

		snprintf(message, sizeof(message), "%d and %d", i / count, i % count);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, try_open(vfs, sides[i / count].path, flags[0], false, &files[0]),
					      message);

		if (flags[0] & R) {
			expect_read(-EAGAIN, files[0]);
		}

		if (flags[0] & W) {
			write_text(files[0], "early");
		}

		TEST_ASSERT_EQUAL_INT_MESSAGE(0, try_open(vfs, sides[i % count].path, flags[1], false, &files[1]),
					      message);

		for (int j = 0; j < 2; j++) {
			const int own = flags[j], other = flags[!j];
			const bool has_data = !j ? false : (flags[0] & W) != 0;
			const bool in_ended = !(own & R) || !(other & W);
			const bool out_ended = !(own & W) || !(other & R);
			const int expected = (((own & R) && has_data) || in_ended ? R : 0) | W |
					     (in_ended && out_ended ? OCRE_VFS_HANGUP : 0);

			TEST_ASSERT_EQUAL_INT_MESSAGE(expected, poll_now(files[j]), message);

			if (own & W) {
				TEST_ASSERT_EQUAL_INT_MESSAGE(other & R ? 1 : -EPIPE, write_now(files[j], "x", 1),
							      message);
			}

			if (own & R) {
				char buffer[8];

				if (has_data) {
					TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(
						5, read_now(files[j], buffer, sizeof(buffer)), message);
				}

				TEST_ASSERT_EQUAL_INT_MESSAGE(other & W ? -EAGAIN : 0,
							      read_now(files[j], buffer, sizeof(buffer)), message);
			}
		}

		ocre_vfs_close(files[i % 2]);
		ocre_vfs_close(files[!(i % 2)]);
	}

	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

static void test_shutdown(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);

	/* The first side writes and ends, before the second one is there. This is the way to be sure that the other
	 * side was there: wait for the end. */

	struct ocre_vfs_file *first = open_file(vfs, "/a");

	write_text(first, "all");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(first, W));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(first, W));
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(first, "x", 1));
	expect_read(-EAGAIN, first);
	TEST_ASSERT_EQUAL_INT(W, poll_now(first));

	struct ocre_vfs_file *second = open_file(vfs, "/a");

	TEST_ASSERT_EQUAL_INT(RW, poll_now(second));
	expect_read(-EAGAIN, first);
	expect_text(second, "all");
	TEST_ASSERT_EQUAL_INT(RW, poll_now(second));
	expect_read(0, second);
	write_text(second, "ok");
	expect_text(first, "ok");
	ocre_vfs_close(second);
	expect_end(first);
	ocre_vfs_close(first);

	/* The same with reading. What was not read is lost. */

	first = open_file(vfs, "/a");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(first, R));
	expect_read(0, first);
	second = open_file(vfs, "/a");
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(second, "x", 1));
	write_text(first, "x");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(second, R));
	expect_read(0, second);
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(first, "x", 1));
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(first));
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(second));
	ocre_vfs_close(first);
	ocre_vfs_close(second);

	/* When both are there, in both orders */

	for (int i = 0; i < 4; i++) {
		first = open_file(vfs, "/a");
		second = open_file(vfs, "/a");

		struct ocre_vfs_file *one = i & 1 ? first : second;
		struct ocre_vfs_file *two = i & 1 ? second : first;

		write_text(one, "rest");
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(one, i & 2 ? RW : W));
		expect_text(two, "rest");
		expect_read(0, two);
		TEST_ASSERT_EQUAL_INT(i & 2 ? -EPIPE : 1, write_now(two, "x", 1));
		expect_read(i & 2 ? 0 : 1, one);
		ocre_vfs_close(one);
		expect_end(two);
		ocre_vfs_close(two);
	}

	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

static void test_packets(void)
{
	static unsigned char packet[SIZE + 1], buffer[SIZE + 1];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *first = open_file(vfs, "/packet");
	struct ocre_vfs_file *file;

	TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, try_open(vfs, "/a", RW, false, &file));
	expect_read(-EAGAIN, first);
	write_text(first, "1");
	write_text(first, "22");

	struct ocre_vfs_file *second = open_file(vfs, "/packet");

	expect_text(second, "1");
	expect_text(second, "22");

	for (size_t size = 1; size <= SIZE; size++) {
		memset(packet, (int)size, size);
		TEST_ASSERT_EQUAL_INT(size, write_now(second, packet, size));

		const bool has_more = write_now(second, "more", 4) == 4;

		TEST_ASSERT_TRUE(has_more || size > SIZE - 16);

		if (size > 1) {
			/* Nothing is lost, and there is still something to read */

			TEST_ASSERT_EQUAL_INT(-EMSGSIZE, read_now(first, buffer, size - 1));
			TEST_ASSERT_TRUE(poll_now(first) & R);
		}

		memset(buffer, 0, sizeof(buffer));
		TEST_ASSERT_EQUAL_INT(size, read_now(first, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_MEMORY(packet, buffer, size);

		if (has_more) {
			expect_text(first, "more");
		}

		expect_read(-EAGAIN, first);
		TEST_ASSERT_EQUAL_INT(W, poll_now(first));
	}

	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, write_now(second, packet, SIZE + 1));

	/* When it is full, a packet is never cut. The rest can be read after the end. */

	int count = 0;

	while (write_now(second, packet, 100) == 100) {
		count++;
	}

	TEST_ASSERT_GREATER_THAN_INT(1, count);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, write_now(second, packet, 100));
	ocre_vfs_close(second);

	while (count--) {
		TEST_ASSERT_EQUAL_INT(100, read_now(first, buffer, sizeof(buffer)));
	}

	expect_end(first);
	ocre_vfs_close(first);
	ocre_vfs_destroy(vfs);
}

/* Data that shows if something is missing, there twice, or in another order */

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define TOTAL 30000
#else
#define TOTAL 300000
#endif

static unsigned char get_byte(uint32_t position, uint32_t seed)
{
	const uint32_t value = (position / 4 + seed) * UINT32_C(2654435761);

	return (unsigned char)(value >> (position % 4 * 8));
}

struct transfer {
	struct ocre_vfs *vfs;
	const char *path;
	uint32_t seed; /* What it sends. The other side sends the opposite. */
	bool packet;
	bool slow;
	struct ocre_vfs_file *file;
	uint32_t sent;
	uint32_t received;
};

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

	while (transfer->sent < TOTAL) {
		const size_t size = next_size(&random, transfer->packet);

		for (size_t i = 0; i < size; i++) {
			buffer[i] = get_byte(transfer->sent + i, transfer->seed);
		}

		if (transfer->slow && !(random >> 16 & 7)) {
			usleep(200);
		}

		const int rc = (int)ocre_vfs_write(transfer->file, buffer, size, 0, false, NULL);

		if (rc <= 0 || (transfer->packet && rc != (int)size)) {
			return -1;
		}

		transfer->sent += rc;
	}

	return ocre_vfs_shutdown(transfer->file, W);
}

static int receive_data(struct transfer *transfer, uint32_t seed)
{
	unsigned char buffer[3 * SIZE];
	uint32_t random = seed;

	for (;;) {
		const size_t size = next_size(&random, transfer->packet);
		const int rc =
			(int)ocre_vfs_read(transfer->file, buffer, transfer->packet ? SIZE : size, 0, false, NULL);

		if (rc <= 0) {
			return rc;
		}

		if (transfer->packet && rc != (int)size) {
			return 1;
		}

		for (int i = 0; i < rc; i++) {
			if (buffer[i] != get_byte(transfer->received + i, seed)) {
				return 2;
			}
		}

		transfer->received += rc;

		if (transfer->slow && !(random >> 16 & 7)) {
			usleep(200);
		}
	}
}

/* One side: opens the pipe, and sends and receives at the same time. It does not matter which one is the first. */

static int run_side(void *arg)
{
	struct transfer *transfer = arg;
	struct worker sender;

	transfer->file = open_file(transfer->vfs, transfer->path);
	if (!transfer->file) {
		return 3;
	}

	worker_start(&sender, send_data, transfer);

	const int received = receive_data(transfer, ~transfer->seed);
	const int sent = worker_join(&sender);

	return received ? received : sent;
}

static void test_nothing_is_lost(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);

	for (int i = 0; i < 6; i++) {
		struct transfer sides[2] = {
			{.vfs = vfs, .path = i & 1 ? "/packet" : "/a", .seed = i, .packet = i & 1, .slow = i & 2},
			{.vfs = other, .path = i & 1 ? "/packet" : "/a", .seed = ~i, .packet = i & 1, .slow = i & 4},
		};
		struct worker workers[2];

		for (int j = 0; j < 2; j++) {
			worker_start(&workers[j], run_side, &sides[j]);
		}

		for (int j = 0; j < 2; j++) {
			TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[j]));
		}

		for (int j = 0; j < 2; j++) {
			TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TOTAL, sides[j].sent);
			TEST_ASSERT_EQUAL_UINT32(sides[j].sent, sides[!j].received);
			ocre_vfs_close(sides[j].file);
		}
	}

	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
	expect_no_files(tmp_dir);
}

/* Two containers open the pipe at the same moment, again and again. They always find each other. */

#define ROUNDS 300

static int meet(void *arg)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	char buffer[4];
	int result = 0;

	for (int i = 0; !result && i < ROUNDS; i++) {
		struct ocre_vfs_file *file = open_file(vfs, "/a");
		const char number = (char)i;

		if (!file) {
			result = 1;
			break;
		}

		/* After it wrote, it waits until the other one was there */

		if (ocre_vfs_write(file, &number, 1, 0, false, NULL) != 1 || ocre_vfs_shutdown(file, W)) {
			result = 2;
		} else if (ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL) != 1 || buffer[0] != number) {
			result = 3;
		} else if (ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL) != 0) {
			result = 4;
		}

		ocre_vfs_close(file);
	}

	ocre_vfs_destroy(vfs);

	return result;
}

static void test_same_moment(void)
{
	struct worker workers[2];

	for (int i = 0; i < 2; i++) {
		worker_start(&workers[i], meet, NULL);
	}

	const int results[] = {worker_join(&workers[0]), worker_join(&workers[1])};

	TEST_ASSERT_EQUAL_INT(0, results[0]);
	TEST_ASSERT_EQUAL_INT(0, results[1]);
	expect_no_files(tmp_dir);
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

/* The first side waits for data, and the second one only reads. The first side has to see the end each time, also
 * when it looks at the pipe while the second side is still on its way in. If not, it waits for one second.
 */

static void test_second_side_only_reads(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);
	int slow = 0;

#ifndef PIPE_IN_MEMORY
	__atomic_store_n(&slow_join, true, __ATOMIC_SEQ_CST);
#endif

	for (int i = 0; i < 20; i++) {
		struct ocre_vfs_file *first = open_file(vfs, "/a");
		struct ocre_vfs_file *second;
		struct worker reader;

		worker_start(&reader, read_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&reader));

		const int64_t start = ocre_vfs_now();

		TEST_ASSERT_EQUAL_INT(0, try_open(other, "/ro", R, false, &second));
		TEST_ASSERT_EQUAL_INT(0, worker_join(&reader));
		slow += ocre_vfs_now() - start > INT64_C(900000000);
		ocre_vfs_close(first);
		ocre_vfs_close(second);
	}

	/* A machine that is busy can be this slow, but not each time */

	TEST_ASSERT_LESS_THAN_INT(10, slow);
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
}

/* If who waits is not woken up, it only looks again after one second */

#ifndef PIPE_IN_MEMORY
static void write_and_leave(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file = open_file(vfs, "/a");

	write_text(file, "last");
	ocre_vfs_close(file);
	ocre_vfs_destroy(vfs);
}

static void only_read(void)
{
	static struct ocre_vfs *vfs;
	static struct ocre_vfs_file *file;

	if (!vfs) {
		vfs = create_files(tmp_dir);
		TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/ro", R, false, &file));
		return;
	}

	ocre_vfs_close(file);
	ocre_vfs_destroy(vfs);
	vfs = NULL;
}

/* The second side comes, and closes its end, just when the first side looks. The end must not get lost. */
static void test_second_side_during_poll(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file = open_file(vfs, "/a");

	before_poll = write_and_leave;
	poll_now(file);
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(file));
	expect_text(file, "last");
	expect_end(file);
	ocre_vfs_close(file);

	file = open_file(vfs, "/a");
	before_poll = only_read;
	poll_now(file);
	TEST_ASSERT_EQUAL_INT(RW, poll_now(file));
	expect_read(0, file);
	write_text(file, "text");
	only_read();
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(file));
	ocre_vfs_close(file);
	ocre_vfs_destroy(vfs);
}
#endif

#ifndef PIPE_IN_MEMORY
/* Another side opens the end that the first side reads, and gives up */
static void give_up(void)
{
	int count = 0;
	const struct dirent *entry;
	DIR *dir = opendir(tmp_path("buses/default"));

	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir))) {
		const char *suffix = strrchr(entry->d_name, '.');

		if (suffix && !strcmp(suffix, ".back")) {
			const int fd = openat(dirfd(dir), entry->d_name, O_WRONLY | O_NONBLOCK | O_CLOEXEC);

			TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
			close(fd);
			count++;
		}
	}

	closedir(dir);
	TEST_ASSERT_EQUAL_INT(1, count);
}

static struct ocre_vfs *second_vfs;
static struct ocre_vfs_file *second_file;

static void come(void)
{
	second_vfs = create_files(tmp_dir);
	second_file = open_file(second_vfs, "/a");
}

/* The first side sees the end of the one that gave up. But the next one is already there. */
static void test_second_side_after_another_one(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file = open_file(vfs, "/a");

	give_up();
	after_poll = come;
	TEST_ASSERT_EQUAL_INT(W, poll_now(file));
	TEST_ASSERT_NULL(after_poll);
	write_text(second_file, "text");
	TEST_ASSERT_EQUAL_INT(RW, poll_now(file));
	expect_text(file, "text");
	ocre_vfs_close(second_file);
	ocre_vfs_destroy(second_vfs);
	TEST_ASSERT_EQUAL_INT(ALL, poll_now(file));
	ocre_vfs_close(file);
	ocre_vfs_destroy(vfs);
}
#endif

static void test_wake_up(void)
{
	static char data[SIZE];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *other = create_files(tmp_dir);
	int64_t waited = 0;

	for (int i = 0; i < 5; i++) {
		struct ocre_vfs_file *first = open_file(vfs, "/a");
		struct ocre_vfs_file *second;
		struct worker reader, writer;

		/* The first side already waits for data when the second one comes */

		worker_start(&reader, read_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&reader));

		int64_t start = ocre_vfs_now();

		second = open_file(other, "/a");
		write_text(second, "abc");
		TEST_ASSERT_EQUAL_INT(3, worker_join(&reader));
		waited += ocre_vfs_now() - start;

		/* Two threads of the same container wait, each one for another direction */

		while (write_now(first, data, sizeof(data)) > 0) {
		}

		worker_start(&reader, read_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&reader));
		worker_start(&writer, write_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&writer));
		start = ocre_vfs_now();

		if (i % 2) {
			write_text(second, "abcd");
			TEST_ASSERT_EQUAL_INT(4, worker_join(&reader));
		}

		while (read_now(second, data, sizeof(data)) > 0) {
		}

		TEST_ASSERT_EQUAL_INT(1, worker_join(&writer));

		if (!(i % 2)) {
			write_text(second, "abcd");
			TEST_ASSERT_EQUAL_INT(4, worker_join(&reader));
		}

		waited += ocre_vfs_now() - start;

		/* The other side leaves */

		while (write_now(first, data, sizeof(data)) > 0) {
		}

		worker_start(&reader, read_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&reader));
		worker_start(&writer, write_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&writer));
		start = ocre_vfs_now();
		ocre_vfs_close(second);
		TEST_ASSERT_EQUAL_INT(0, worker_join(&reader));
		TEST_ASSERT_EQUAL_INT(-EPIPE, worker_join(&writer));
		waited += ocre_vfs_now() - start;
		ocre_vfs_close(first);

		/* The second side only reads, so there is nothing to wait for */

		first = open_file(vfs, "/a");
		worker_start(&reader, read_one, first);
		TEST_ASSERT_TRUE(worker_wait_blocked(&reader));
		start = ocre_vfs_now();
		TEST_ASSERT_EQUAL_INT(0, try_open(other, "/ro", R, false, &second));
		TEST_ASSERT_EQUAL_INT(0, worker_join(&reader));
		waited += ocre_vfs_now() - start;
		ocre_vfs_close(first);
		ocre_vfs_close(second);
	}

	TEST_ASSERT_LESS_THAN_INT(4000, (int)(waited / 1000000));
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(other);
}

/* The first side waits, because the pipe is full. The second one comes, but never reads. */
static void test_full_without_reader(void)
{
	static char data[SIZE];
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *first = open_file(vfs, "/a");
	struct ocre_vfs_file *second;

	while (write_now(first, data, sizeof(data)) > 0) {
	}

#ifndef PIPE_IN_MEMORY
	/* The kernel does not tell it, so the first side has to look again after some time */

	int64_t timeout = OCRE_VFS_FOREVER;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(first, &timeout));
	TEST_ASSERT_TRUE(timeout <= 1000000000);
	TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/wo", W, false, &second));
#else
	struct worker writer;

	worker_start(&writer, write_one, first);
	TEST_ASSERT_TRUE(worker_wait_blocked(&writer));
	TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/wo", W, false, &second));
	TEST_ASSERT_EQUAL_INT(-EPIPE, worker_join(&writer));
#endif

	TEST_ASSERT_EQUAL_INT(W, poll_now(first));
	TEST_ASSERT_EQUAL_INT(-EPIPE, write_now(first, "x", 1));
	ocre_vfs_close(first);
	ocre_vfs_close(second);
	ocre_vfs_destroy(vfs);
}

/* Each allocation fails once. After that, everything works. */
static void test_no_memory(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *files[2] = {NULL, NULL};

	for (int i = 0; i < 2; i++) {
		bool failed = true;

		for (int n = 1; failed; n++) {
			TEST_ASSERT_LESS_THAN_INT(100, n);
			fail_alloc_start(n);
			const int rc = try_open(vfs, "/a", RW, false, &files[i]);
			failed = fail_alloc_stop();
			TEST_ASSERT_TRUE(!rc || (failed && rc == -ENOMEM));

			if (failed && !rc) {
				/* It also works if only the leftovers of others cannot be removed */

				ocre_vfs_close(files[i]);

				if (i) {
					expect_end(files[0]);
					ocre_vfs_close(files[0]);
					files[0] = open_file(vfs, "/a");
				}
			}
		}

		if (!i) {
			write_text(files[0], "still here");
		}
	}

	write_text(files[0], "!");
	TEST_ASSERT_TRUE(poll_now(files[1]) & R);
	ocre_vfs_close(files[0]);
	ocre_vfs_close(files[1]);
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

#ifndef PIPE_IN_MEMORY

/* Between two containers there are processes, which can end or be stopped at any time */

static int send_all(struct ocre_vfs *vfs, struct ocre_vfs_file *file)
{
	struct transfer transfer = {.vfs = vfs, .file = file, .seed = 7};

	return send_data(&transfer);
}

/* What the other process does: opens the pipe, and then sends data or nothing, until it is killed */

static int run_process(char **args)
{
	strcpy(tmp_dir, args[1]);

	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file = vfs ? open_file(vfs, "/a") : NULL;

	(void)!write(atoi(args[2]), "x", 1);

	if (file) {
		if (!strcmp(args[3], "send")) {
			send_all(vfs, file);
		}

		pause();
	}

	return 1;
}

/* The process runs this program again. A copy made by fork() alone would believe that it has the thread that waits for
 * the files of the drivers, if this process has it, or if the thread is just ending. */

static pid_t start_process(const char *action)
{
	int pipes[2];
	char fd[12];
	char byte;

	TEST_ASSERT_EQUAL_INT(0, pipe(pipes));
	snprintf(fd, sizeof(fd), "%d", pipes[1]);

	pid_t pid = fork();
	if (!pid) {
		execl("/proc/self/exe", "other", tmp_dir, fd, action, NULL);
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
	struct ocre_vfs_file *file, *next;

	/* Alone. The next one is the first side of a new pipe. */

	end_process(start_process("open"));
	file = open_file(vfs, "/a");
	expect_read(-EAGAIN, file);
	TEST_ASSERT_EQUAL_INT(W, poll_now(file));
	ocre_vfs_close(file);
	expect_no_files(tmp_dir);

	/* As the second side, and as the first one, in the middle of its data */

	for (int i = 0; i < 2; i++) {
		pid_t pid;

		if (i) {
			pid = start_process("send");
			file = open_file(vfs, "/a");
		} else {
			file = open_file(vfs, "/a");
			pid = start_process("send");
		}

		TEST_ASSERT_NOT_NULL(file);
		TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(vfs, "/a", RW, false, &next));

		unsigned char buffer[1000];
		uint32_t total = 0;
		int rc;

		while (total < 100000) {
			rc = (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
			TEST_ASSERT_GREATER_THAN_INT(0, rc);
			for (int j = 0; j < rc; j++) {
				TEST_ASSERT_EQUAL_HEX8(get_byte(total++, 7), buffer[j]);
			}
		}

		write_text(file, "not read");
		end_process(pid);

		/* It can start again at once */

		next = open_file(vfs, "/a");
		TEST_ASSERT_NOT_NULL(next);

		while ((rc = (int)read_now(file, buffer, sizeof(buffer))) > 0) {
			for (int j = 0; j < rc; j++) {
				TEST_ASSERT_EQUAL_HEX8(get_byte(total++, 7), buffer[j]);
			}
		}

		TEST_ASSERT_EQUAL_INT(0, rc);
		expect_end(file);
		expect_read(-EAGAIN, next);
		ocre_vfs_close(file);
		ocre_vfs_close(next);
		expect_no_files(tmp_dir);
	}

	ocre_vfs_destroy(vfs);
}

/* As a container that is paused */

static void test_stopped_process(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	pid_t pid = start_process("send");
	struct ocre_vfs_file *next;
	int status;

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGSTOP));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, WUNTRACED));
	TEST_ASSERT_TRUE(WIFSTOPPED(status));

	/* It still has its side */

	struct transfer transfer = {.vfs = vfs, .file = open_file(vfs, "/a"), .seed = 0};

	TEST_ASSERT_NOT_NULL(transfer.file);
	TEST_ASSERT_EQUAL_INT(-EBUSY, try_open(vfs, "/a", RW, false, &next));
	write_text(transfer.file, "x");
	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGCONT));
	TEST_ASSERT_EQUAL_INT(0, receive_data(&transfer, 7));
	TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TOTAL, transfer.received);
	end_process(pid);
	expect_end(transfer.file);
	ocre_vfs_close(transfer.file);

	/* The next one that uses the bus removes what it left */

	ocre_vfs_close(open_file(vfs, "/b"));
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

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
	struct ocre_vfs_file *first = open_file(vfs, "/a");
	struct ocre_vfs_file *second = open_file(vfs, "/a");

	write_text(first, "far away");
	expect_text(second, "far away");
	expect_read(-EAGAIN, second);
	ocre_vfs_close(first);
	ocre_vfs_close(second);
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	ocre_vfs_destroy(vfs);
	expect_no_files(path);
}

/* Somebody else has the lock on the directory, or was killed while it opened the pipe */

static void test_open_interrupted(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *first = open_file(vfs, "/a");
	struct ocre_vfs_file *second;
	struct dirent *entry;
	char path[160], fifo[600] = "";

	snprintf(path, sizeof(path), "%s/buses/default", tmp_dir);

	DIR *dir = opendir(path);

	TEST_ASSERT_NOT_NULL(dir);
	TEST_ASSERT_EQUAL_INT(0, flock(dirfd(dir), LOCK_EX));
	TEST_ASSERT_EQUAL_INT(0, try_open(vfs, "/a", RW, true, &second));
	expect_read(-EAGAIN, second);
	TEST_ASSERT_EQUAL_INT(-EAGAIN, write_now(second, "x", 1));
	TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(second, W));
	TEST_ASSERT_EQUAL_INT(0, poll_now(second));

	while ((entry = readdir(dir))) {
		if (strstr(entry->d_name, ".back")) {
			snprintf(fifo, sizeof(fifo), "%s/%s", path, entry->d_name);
		}
	}

	/* The first side does not take this for the end */

	int fd = open(fifo, O_WRONLY | O_NONBLOCK);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	close(fd);
	TEST_ASSERT_EQUAL_INT(W, poll_now(first));
	expect_read(-EAGAIN, first);
	TEST_ASSERT_EQUAL_INT(0, flock(dirfd(dir), LOCK_UN));
	closedir(dir);

	/* The first side seems to leave at this moment, so its files are already missing */

	char hidden[600], away[600];

	snprintf(hidden, sizeof(hidden), "%.*s", (int)(strlen(fifo) - strlen(".back")), fifo);
	snprintf(away, sizeof(away), "%s", tmp_path("away"));
	TEST_ASSERT_EQUAL_INT(0, rename(hidden, away));
	usleep(100000);
	expect_read(-EAGAIN, second);
	expect_read(-EAGAIN, first);
	TEST_ASSERT_EQUAL_INT(0, rename(away, hidden));

	/* Now it continues */

	TEST_ASSERT_EQUAL_INT(2, ocre_vfs_write(second, "ab", 2, 0, false, NULL));
	expect_text(first, "ab");
	ocre_vfs_close(first);
	ocre_vfs_close(second);
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

/* Allows count more open files. A negative value removes the limit. */

static void allow_files(int count)
{
	struct rlimit limit;

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &limit));
	limit.rlim_cur = limit.rlim_max;

	if (count >= 0) {
		/* The next one gets the lowest free number */

		const int next = dup(0);

		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, next);
		close(next);
		limit.rlim_cur = next + count;
	}

	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));
}

/* Wherever there are too many open files, it fails cleanly, and works later */

static void test_no_descriptors(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *files[2];
	int64_t timeout;

	/* The thread that watches also needs some, so it has to be there before */

	files[0] = open_file(vfs, "/a");
	poll_now(files[0]);
	ocre_vfs_close(files[0]);

	for (int i = 0; i < 2; i++) {
		int rc = -EMFILE;
		int failures = 0;

		for (; rc; failures += rc != 0) {
			TEST_ASSERT_LESS_THAN_INT(20, failures);
			allow_files(failures);
			rc = try_open(vfs, "/a", RW, false, &files[i]);
			allow_files(-1);
			TEST_ASSERT_TRUE(!rc || rc == -EMFILE);

			if (i && rc) {
				/* The first side did not notice anything */

				expect_read(-EAGAIN, files[0]);
				TEST_ASSERT_EQUAL_INT(W, poll_now(files[0]));
			}
		}

		TEST_ASSERT_GREATER_THAN_INT(3, failures);

		if (!i) {
			write_text(files[0], "early");
		}
	}

	/* The first side cannot change its descriptors now. It does this later. */

	allow_files(0);
	write_text(files[0], " and late");
	TEST_ASSERT_EQUAL_INT(W, ocre_vfs_poll(files[0], &timeout));
	allow_files(-1);
	expect_text(files[1], "early and late");

	/* To wait for both directions */

	char data[SIZE] = "";

	while (write_now(files[1], data, sizeof(data)) > 0) {
	}

	allow_files(0);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(files[1], &timeout));
	TEST_ASSERT_LESS_THAN_INT64(1000000000, timeout);
	allow_files(-1);
	ocre_vfs_close(files[1]);

	while (read_now(files[0], data, sizeof(data)) > 0) {
	}

	expect_end(files[0]);
	ocre_vfs_close(files[0]);

	/* To end writing before the second side is there */

	files[0] = open_file(vfs, "/a");
	write_text(files[0], "all");
	allow_files(0);
	TEST_ASSERT_EQUAL_INT(-EMFILE, ocre_vfs_shutdown(files[0], W));
	allow_files(-1);
	write_text(files[0], " of it");
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(files[0], W));
	files[1] = open_file(vfs, "/a");
	expect_text(files[1], "all of it");
	expect_read(0, files[1]);
	ocre_vfs_close(files[0]);
	ocre_vfs_close(files[1]);
	ocre_vfs_destroy(vfs);
	expect_no_files(tmp_dir);
}

#endif

#ifdef PIPE_IN_MEMORY
int main(void)
{
#else
int main(int argc, char **argv)
{
	/* As in the threads of the containers */

	signal(SIGPIPE, SIG_IGN);

	if (argc > 1) {
		return run_process(argv);
	}
#endif

	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_open);
	RUN_TEST(test_first_side);
	RUN_TEST(test_restart);
	RUN_TEST(test_one_direction);
	RUN_TEST(test_shutdown);
	RUN_TEST(test_packets);
	RUN_TEST(test_nothing_is_lost);
	RUN_TEST(test_same_moment);
	RUN_TEST(test_wake_up);
	RUN_TEST(test_second_side_only_reads);
	RUN_TEST(test_full_without_reader);
	RUN_TEST(test_no_memory);
#ifndef PIPE_IN_MEMORY
	RUN_TEST(test_second_side_during_poll);
	RUN_TEST(test_second_side_after_another_one);
	RUN_TEST(test_killed_process);
	RUN_TEST(test_stopped_process);
	RUN_TEST(test_long_directory);
	RUN_TEST(test_open_interrupted);
	RUN_TEST(test_no_descriptors);
#endif

	return UNITY_END();
}
