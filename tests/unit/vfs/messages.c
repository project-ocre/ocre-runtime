/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver messages, with several containers. There are two programs: one with the way for Linux, and one with
 * MESSAGES_IN_MEMORY for the other systems.
 */

#define _GNU_SOURCE

/* The boards only have this way */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define MESSAGES_IN_MEMORY
#endif

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef MESSAGES_IN_MEMORY
#include <sys/socket.h>
#include <sys/wait.h>
#endif

#include <unity.h>

#include <ocre/vfs.h>
#include "../../../src/vfs/vfs_container.h"

#include "fail_alloc.h"
#include "files.h"
#include "worker.h"

#define LIST(...) ((const char *const[]){__VA_ARGS__, NULL})

#define NAME_64	  "a123456789012345678901234567890123456789012345678901234567890123"

#ifndef MESSAGES_IN_MEMORY
static pid_t other_process; /* Of the test that runs now */
#endif

void setUp(void)
{
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();

#ifndef MESSAGES_IN_MEMORY
	if (other_process > 0) {
		kill(other_process, SIGKILL);
		waitpid(other_process, NULL, 0);
		other_process = 0;
	}
#endif

	tmp_dir_remove();
}

/* The files of a container, without a container. The bus is mounted on /bus, and on /lost with the option lost. */

static struct ocre_vfs *create_files(const char *workdir)
{
	struct ocre_vfs *vfs = ocre_vfs_create(LIST("/bus=messages", "/lost=messages,lost"), workdir, NULL, NULL);

	if (vfs) {
		ocre_vfs_start(vfs);
	}

	return vfs;
}

/* Does not use the functions of Unity, because it is also for other threads and processes */

static struct ocre_vfs_file *open_in(struct ocre_vfs *vfs, const char *bus, const char *topic, int flags)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file = NULL;

	ocre_vfs_find(vfs, bus, &mount, &relative);

	return ocre_vfs_open(vfs, mount, topic, flags, false, NULL, &file) ? NULL : file;
}

static struct ocre_vfs_file *open_topic(struct ocre_vfs *vfs, const char *topic, int flags)
{
	return open_in(vfs, "/bus", topic, flags);
}

static ssize_t read_topic(struct ocre_vfs_file *file, char *buffer, size_t size)
{
	return ocre_vfs_read(file, buffer, size, 0, true, NULL);
}

static ssize_t write_topic(struct ocre_vfs_file *file, const char *buffer, size_t size)
{
	return ocre_vfs_write(file, buffer, size, 0, true, NULL);
}

static int count_topics(struct ocre_vfs *vfs)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	char name[80];
	int count = 0;

	ocre_vfs_find(vfs, "/bus", &mount, &relative);

	while (!ocre_vfs_readdir(vfs, mount, "", count, name, sizeof(name))) {
		count++;
	}

	return count;
}

/* Nothing stays in the directory of the bus */

static void expect_no_files(const char *workdir)
{
#ifndef MESSAGES_IN_MEMORY
	char path[512];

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
		"/x=messages",
		"/x=messages,topic=a",
		"/x=messages,topic=a.b_c-0,bus=default",
		"/x=messages,bus=" NAME_64,
		"/x=messages,topic=" NAME_64 ",ro",
		"/x=messages,wo",
		"/x=messages,ro,lost",
		"/x=messages,lost",
	};
	static const char *const invalid[] = {
		"/x=messages,topic",
		"/x=messages,topic=",
		"/x=messages,topic=Upper",
		"/x=messages,topic=.all",
		"/x=messages,topic=a/b",
		"/x=messages,topic=a\\,b",
		"/x=messages,topic=" NAME_64 "4",
		"/x=messages,bus",
		"/x=messages,bus=",
		"/x=messages,bus=..",
		"/x=messages,bus=../default",
		"/x=messages,bus=" NAME_64 "4",
		"/x=messages,ro=1",
		"/x=messages,wo=1",
		"/x=messages,lost=1",
		"/x=messages,ro,wo",
		"/x=messages,wo,lost",
		"/x=messages,ro,wo,lost",
		"/x=messages,name=a",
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

	/* Nobody used a bus */

	TEST_ASSERT_FALSE(tmp_exists("buses"));
}

/* What a container can ask for, and is not there */

static void test_wrong_paths(void)
{
	struct ocre_vfs *vfs = ocre_vfs_create(LIST("/bus=messages", "/topic=messages,topic=a"), tmp_dir, NULL, NULL);
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file;
	char name[80];

	TEST_ASSERT_NOT_NULL(vfs);
	ocre_vfs_start(vfs);

	ocre_vfs_find(vfs, "/bus", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_open(vfs, mount, "Upper", OCRE_VFS_READ, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_open(vfs, mount, "a/b", OCRE_VFS_READ, false, NULL, &file));

	/* A topic is not a directory */

	ocre_vfs_find(vfs, "/topic", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_readdir(vfs, mount, "", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_open(vfs, mount, "x", OCRE_VFS_READ, false, NULL, &file));

	ocre_vfs_destroy(vfs);
}

static void test_contexts(void)
{
	char here_path[256], there_path[256];
	char buffer[8];

	tmp_mkdir("here");
	tmp_mkdir("there");
	snprintf(here_path, sizeof(here_path), "%s", tmp_path("here"));
	snprintf(there_path, sizeof(there_path), "%s", tmp_path("there"));

	struct ocre_vfs *here = create_files(here_path);
	struct ocre_vfs *there = create_files(there_path);
	struct ocre_vfs *also_there = create_files(there_path);
	struct ocre_vfs_file *in_here = open_topic(here, "a", OCRE_VFS_READ);
	struct ocre_vfs_file *all_here = open_topic(here, ".all", OCRE_VFS_READ);
	struct ocre_vfs_file *in_there = open_topic(there, "a", OCRE_VFS_READ);
	struct ocre_vfs_file *out_there = open_topic(also_there, "a", OCRE_VFS_WRITE);
	struct ocre_vfs_file *other = open_topic(also_there, "b", OCRE_VFS_WRITE);

	TEST_ASSERT_TRUE(in_here && all_here && in_there && out_there && other);
	TEST_ASSERT_EQUAL_INT(1, count_topics(here));
	TEST_ASSERT_EQUAL_INT(2, count_topics(there));
	TEST_ASSERT_EQUAL_INT(1, write_topic(out_there, "x", 1));
	TEST_ASSERT_EQUAL_INT(1, read_topic(in_there, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_topic(in_here, buffer, sizeof(buffer)));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_topic(all_here, buffer, sizeof(buffer)));

	ocre_vfs_close(in_here);
	ocre_vfs_close(all_here);
	ocre_vfs_close(in_there);
	ocre_vfs_close(out_there);
	ocre_vfs_close(other);
	ocre_vfs_destroy(here);
	ocre_vfs_destroy(there);
	ocre_vfs_destroy(also_there);
	expect_no_files(here_path);
	expect_no_files(there_path);
}

static int read_one(void *file)
{
	char buffer[8];

	return (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
}

/* If who waits is not woken up, the test does not end: the unit tests build the core without the wait of one second
 * after which it looks again by itself.
 */

static void test_wake_up(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs *sender = create_files(tmp_dir);
	struct ocre_vfs_file *in = open_topic(vfs, "a", OCRE_VFS_READ);
	struct ocre_vfs_file *out = open_topic(sender, "a", OCRE_VFS_WRITE);

	TEST_ASSERT_TRUE(in && out);

	for (int i = 0; i < 5; i++) {
		struct worker worker;

		worker_start(&worker, read_one, in);
		TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

		TEST_ASSERT_EQUAL_INT(3, write_topic(out, "abc", 3));
		TEST_ASSERT_EQUAL_INT(3, worker_join(&worker));
	}

	ocre_vfs_close(in);
	ocre_vfs_close(out);
	ocre_vfs_destroy(vfs);
	ocre_vfs_destroy(sender);
}

/* Each allocation fails once. After that, everything works. */

static void test_no_memory(void)
{
	char buffer[16] = "";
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
	struct ocre_vfs_file *in = open_topic(vfs, "a", OCRE_VFS_READ);
	struct ocre_vfs_file *all = open_topic(vfs, ".all", OCRE_VFS_READ);

	TEST_ASSERT_TRUE(in && all);

	failed = true;
	for (int n = 1; failed; n++) {
		TEST_ASSERT_LESS_THAN_INT(100, n);
		fail_alloc_start(n);
		struct ocre_vfs_file *file = open_topic(vfs, "b", OCRE_VFS_READ);
		failed = fail_alloc_stop();

		/* On Linux, it also works if only the leftovers of others cannot be removed */

		TEST_ASSERT_TRUE(failed || file);

		if (file) {
			ocre_vfs_close(file);
		}
		TEST_ASSERT_EQUAL_INT(1, count_topics(vfs));
	}

	struct ocre_vfs_file *out = open_topic(vfs, "a", OCRE_VFS_WRITE);
	int sent = 0;

	failed = true;
	for (int n = 1; failed; n++) {
		TEST_ASSERT_LESS_THAN_INT(100, n);
		fail_alloc_start(n);
		const ssize_t rc = write_topic(out, "x", 1);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -ENOMEM : 1, rc);
		sent++;
	}

	TEST_ASSERT_GREATER_THAN_INT(1, sent);

	/* Some of them can have got it although others did not. The last one is complete. */

	while (read_topic(in, buffer, sizeof(buffer)) > 0) {
	}
	while (read_topic(all, buffer, sizeof(buffer)) > 0) {
	}
	TEST_ASSERT_EQUAL_STRING_LEN("a\nx", buffer, 3);

	/* The list */

	const struct ocre_vfs_mount *mount;
	const char *relative;
	char name[80];

	ocre_vfs_find(vfs, "/bus", &mount, &relative);
	failed = true;
	for (int n = 1; failed; n++) {
		TEST_ASSERT_LESS_THAN_INT(100, n);
		fail_alloc_start(n);
		const int rc = ocre_vfs_readdir(vfs, mount, "", 0, name, sizeof(name));
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -ENOMEM : 0, rc);
	}

	TEST_ASSERT_EQUAL_STRING("a", name);
	ocre_vfs_close(in);
	ocre_vfs_close(all);
	ocre_vfs_close(out);
	ocre_vfs_destroy(vfs);
}

/* Several containers send to the same readers at the same time */

#define SENDERS	 4
#define MESSAGES 300

static void *send_messages(void *arg)
{
	const int id = (int)(intptr_t)arg;
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *file = vfs ? open_topic(vfs, "busy", OCRE_VFS_WRITE) : NULL;
	intptr_t sent = 0;

	for (int i = 0; file && i < MESSAGES; i++) {
		char message[1024];
		const size_t size = 3 + (i * 37 + id) % (sizeof(message) - 2);

		memset(message, id + i, size);
		message[0] = (char)id;
		message[1] = (char)(i >> 8);
		message[2] = (char)i;
		sent += write_topic(file, message, size) == (ssize_t)size;

		if (!(i % 16)) {
			usleep(1000);
		}
	}

	if (file) {
		ocre_vfs_close(file);
	}

	ocre_vfs_destroy(vfs);

	return (void *)sent;
}

/* Reads what there is, and returns how many messages this was. last has the number of the last one of each sender. skip
 * is the size of the line with the topic. If lost is not NULL, the file has the option, and this is added to it. */

static int check_messages(struct ocre_vfs_file *file, size_t skip, int *last, int *lost)
{
	const size_t topic_size = skip;
	static char message[1101];
	ssize_t size;
	int count = 0;

	while ((size = read_topic(file, message, sizeof(message))) > 0) {
		if (lost) {
			char *end;

			*lost += (int)strtoul(message + topic_size, &end, 10);
			TEST_ASSERT_EQUAL_INT('\n', *end);
			skip = end + 1 - message;
		}

		const unsigned char *data = (unsigned char *)message + skip;
		const int id = data[0];
		const int number = data[1] << 8 | data[2];

		TEST_ASSERT_LESS_THAN_INT(SENDERS, id);
		TEST_ASSERT_EQUAL_INT(3 + (number * 37 + id) % 1022, size - skip);

		for (ssize_t i = 3; i < size - (ssize_t)skip; i++) {
			TEST_ASSERT_EQUAL_HEX8((id + number) & 0xff, data[i]);
		}

		/* Some can be missing, but they are in order */

		TEST_ASSERT_GREATER_THAN_INT(last[id], number);
		last[id] = number;
		count++;
	}

	TEST_ASSERT_EQUAL_INT(-EAGAIN, size);

	return count;
}

static void test_many_senders(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	struct ocre_vfs_file *one = open_topic(vfs, "busy", OCRE_VFS_READ);
	struct ocre_vfs_file *all = open_topic(vfs, ".all", OCRE_VFS_READ);
	struct ocre_vfs_file *idle = open_topic(vfs, "busy", OCRE_VFS_READ);
	struct ocre_vfs_file *counting[3] = {
		open_in(vfs, "/lost", "busy", OCRE_VFS_READ),
		open_in(vfs, "/lost", ".all", OCRE_VFS_READ),
		/* This one does not read until the end */
		open_in(vfs, "/lost", "busy", OCRE_VFS_READ),
	};
	int received[3] = {0}, lost[3] = {0};
	int last[3][SENDERS] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}, {-1, -1, -1, -1}};
	int last_one[SENDERS] = {-1, -1, -1, -1}, last_all[SENDERS] = {-1, -1, -1, -1};
	int last_idle[SENDERS] = {-1, -1, -1, -1};
	pthread_t threads[SENDERS];

	TEST_ASSERT_TRUE(one && all && idle && counting[0] && counting[1] && counting[2]);

	for (int i = 0; i < SENDERS; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&threads[i], NULL, send_messages, (void *)(intptr_t)i));
	}

	for (int i = 0; i < 100; i++) {
		check_messages(one, 0, last_one, NULL);
		check_messages(all, 5, last_all, NULL);
		received[0] += check_messages(counting[0], 0, last[0], &lost[0]);
		if (i % 10 == 0) {
			received[1] += check_messages(counting[1], 5, last[1], &lost[1]);
		}
		usleep(500);
	}

	for (int i = 0; i < SENDERS; i++) {
		void *sent;

		TEST_ASSERT_EQUAL_INT(0, pthread_join(threads[i], &sent));
		TEST_ASSERT_EQUAL_INT(MESSAGES, (int)(intptr_t)sent);
	}

	check_messages(one, 0, last_one, NULL);
	check_messages(all, 5, last_all, NULL);
	TEST_ASSERT_EQUAL_INT(16, check_messages(idle, 0, last_idle, NULL));

	/* Each message was either received or counted */

	for (int i = 0; i < 3; i++) {
		received[i] += check_messages(counting[i], i == 1 ? 5 : 0, last[i], &lost[i]);
		TEST_ASSERT_EQUAL_INT(SENDERS * MESSAGES, received[i] + lost[i]);
		ocre_vfs_close(counting[i]);
	}

	TEST_ASSERT_EQUAL_INT(16, received[2]);

	ocre_vfs_close(one);
	ocre_vfs_close(all);
	ocre_vfs_close(idle);
	ocre_vfs_destroy(vfs);
}

/* A file that was just opened is not lost if others look at the bus at the same time */

static bool stop_listing; /* Atomic */

static void *list_topics(void *arg)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);

	while (vfs && !__atomic_load_n(&stop_listing, __ATOMIC_SEQ_CST)) {
		count_topics(vfs);
		usleep(100);
	}

	ocre_vfs_destroy(vfs);

	return NULL;
}

static void test_open_and_list(void)
{
	struct ocre_vfs *vfs = create_files(tmp_dir);
	pthread_t threads[2];
	char buffer[8];

	__atomic_store_n(&stop_listing, false, __ATOMIC_SEQ_CST);

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&threads[i], NULL, list_topics, NULL));
	}

	for (int i = 0; i < 500; i++) {
		struct ocre_vfs_file *file = open_topic(vfs, "new", OCRE_VFS_READ | OCRE_VFS_WRITE);

		TEST_ASSERT_NOT_NULL(file);
		TEST_ASSERT_EQUAL_INT(1, write_topic(file, "x", 1));
		TEST_ASSERT_EQUAL_INT(1, read_topic(file, buffer, sizeof(buffer)));
		TEST_ASSERT_EQUAL_INT(1, count_topics(vfs));
		ocre_vfs_close(file);
		TEST_ASSERT_EQUAL_INT(0, count_topics(vfs));
	}

	__atomic_store_n(&stop_listing, true, __ATOMIC_SEQ_CST);

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, pthread_join(threads[i], NULL));
	}

	ocre_vfs_destroy(vfs);
}

#ifndef MESSAGES_IN_MEMORY

/* The process of a container can end or be stopped at any time */

static int run_reader(const char *workdir, int in, int out)
{
	struct ocre_vfs *vfs = create_files(workdir);
	struct ocre_vfs_file *file = vfs ? open_topic(vfs, "a", OCRE_VFS_READ) : NULL;
	struct ocre_vfs_file *counting = vfs ? open_in(vfs, "/lost", "a", OCRE_VFS_READ) : NULL;
	char buffer[8];

	if (!file || !counting || write(out, "x", 1) != 1 || read(in, buffer, 1) != 1) {
		return 1;
	}

	for (char expected = 'a' + 4; expected < 'a' + 20; expected++) {
		if (read_topic(file, buffer, sizeof(buffer)) != 1 || buffer[0] != expected) {
			return 2;
		}
	}

	if (read_topic(counting, buffer, sizeof(buffer)) != 3 || memcmp(buffer, "4\ne", 3) ||
	    read_topic(counting, buffer, sizeof(buffer)) != 3 || memcmp(buffer, "0\nf", 3)) {
		return 3;
	}

	return 0;
}

static pid_t start_reader(const char *workdir, int *pipes)
{
	char buffer;

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, pipes));

	pid_t pid = fork();
	if (!pid) {
		_exit(run_reader(workdir, pipes[1], pipes[1]));
	}

	TEST_ASSERT_GREATER_THAN_INT(0, pid);
	other_process = pid;
	TEST_ASSERT_EQUAL_INT(1, read(pipes[0], &buffer, 1));

	return pid;
}

/* As in the daemon and daemonless programs: who sends is in other processes */
static void test_from_processes(void)
{
	const char *workdir = tmp_dir;
	struct ocre_vfs *vfs = create_files(workdir);
	struct ocre_vfs_file *files[3] = {
		open_in(vfs, "/lost", "busy", OCRE_VFS_READ),
		open_in(vfs, "/lost", ".all", OCRE_VFS_READ),
		/* This one does not read until the end */
		open_in(vfs, "/lost", "busy", OCRE_VFS_READ),
	};
	int received[3] = {0}, lost[3] = {0};
	int last[3][SENDERS] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}, {-1, -1, -1, -1}};
	pid_t pids[SENDERS];

	TEST_ASSERT_TRUE(files[0] && files[1] && files[2]);

	for (int i = 0; i < SENDERS; i++) {
		pids[i] = fork();
		if (!pids[i]) {
			_exit(send_messages((void *)(intptr_t)i) == (void *)(intptr_t)MESSAGES ? 0 : 1);
		}
		TEST_ASSERT_GREATER_THAN_INT(0, pids[i]);
	}

	for (int i = 0; i < 100; i++) {
		received[i % 2] += check_messages(files[i % 2], i % 2 ? 5 : 0, last[i % 2], &lost[i % 2]);
		usleep(300);
	}

	for (int i = 0; i < SENDERS; i++) {
		int status;

		TEST_ASSERT_EQUAL_INT(pids[i], waitpid(pids[i], &status, 0));
		TEST_ASSERT_EQUAL_HEX(0, status);
	}

	for (int i = 0; i < 3; i++) {
		received[i] += check_messages(files[i], i == 1 ? 5 : 0, last[i], &lost[i]);
		TEST_ASSERT_EQUAL_INT(SENDERS * MESSAGES, received[i] + lost[i]);
		ocre_vfs_close(files[i]);
	}

	TEST_ASSERT_EQUAL_INT(16, received[2]);
	ocre_vfs_destroy(vfs);
}

static void test_stopped_process(void)
{
	const char *workdir = tmp_dir;
	int pipes[2];
	int status;
	pid_t pid = start_reader(workdir, pipes);
	struct ocre_vfs *vfs = create_files(workdir);
	struct ocre_vfs_file *file = open_topic(vfs, "a", OCRE_VFS_WRITE);

	/* It cannot do anything now, but its oldest messages are removed */

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGSTOP));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, WUNTRACED));
	TEST_ASSERT_TRUE(WIFSTOPPED(status));

	for (char c = 'a'; c < 'a' + 20; c++) {
		TEST_ASSERT_EQUAL_INT(1, write_topic(file, &c, 1));
	}

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGCONT));
	TEST_ASSERT_EQUAL_INT(1, write(pipes[0], "x", 1));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	other_process = 0;
	TEST_ASSERT_EQUAL_HEX(0, status);

	ocre_vfs_close(file);
	ocre_vfs_destroy(vfs);
	close(pipes[0]);
	close(pipes[1]);
}

/* If a user has too many pipes, the kernel makes the new ones too small for the queue */
static void test_small_pipe(void)
{
	const char *directory = tmp_dir;
	char path[160];
	char buffer[8];

	struct ocre_vfs *vfs = create_files(directory);
	struct ocre_vfs_file *in = open_in(vfs, "/lost", "a", OCRE_VFS_READ);
	struct dirent *entry;

	TEST_ASSERT_NOT_NULL(in);
	snprintf(path, sizeof(path), "%s/buses/default", directory);
	DIR *dir = opendir(path);
	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir)) && entry->d_name[0] != 'a') {
	}

	TEST_ASSERT_NOT_NULL(entry);
	int fd = openat(dirfd(dir), entry->d_name, O_RDWR | O_NONBLOCK);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_GREATER_THAN_INT(0, fcntl(fd, F_SETPIPE_SZ, sysconf(_SC_PAGESIZE)));
	closedir(dir);

	struct ocre_vfs_file *out = open_topic(vfs, "a", OCRE_VFS_WRITE);
	TEST_ASSERT_NOT_NULL(out);

	for (int i = 0; i < 200; i++) {
		const char number = (char)i;

		TEST_ASSERT_EQUAL_INT(1, write_topic(out, &number, 1));
	}

	/* There are less of them, but it is still the oldest ones that are lost, and all of these are counted */

	int count = 0;
	int last = -1;
	ssize_t size;

	while ((size = read_topic(in, buffer, sizeof(buffer))) > 0) {
		TEST_ASSERT_EQUAL_INT(last + 1 + atoi(buffer), (unsigned char)buffer[size - 1]);
		last = (unsigned char)buffer[size - 1];
		count++;
	}

	TEST_ASSERT_GREATER_THAN_INT(0, count);
	TEST_ASSERT_LESS_THAN_INT(16, count);
	TEST_ASSERT_EQUAL_INT(199, last);

	/* The number does not start again. It is at the beginning of what is in the pipe. */

	char record[2048];
	const uint32_t almost = UINT32_MAX - 1;

	TEST_ASSERT_EQUAL_INT(1, write_topic(out, "x", 1));
	size = read(fd, record, sizeof(record));
	TEST_ASSERT_GREATER_THAN_INT(1024, size);
	memcpy(record, &almost, sizeof(almost));
	TEST_ASSERT_EQUAL_INT(size, write(fd, record, size));
	close(fd);

	for (int i = 0; i < 20; i++) {
		TEST_ASSERT_EQUAL_INT(1, write_topic(out, "x", 1));
	}

	char maximum[16] = "";

	TEST_ASSERT_EQUAL_INT(12, read_topic(in, maximum, sizeof(maximum) - 1));
	TEST_ASSERT_EQUAL_STRING("4294967295\nx", maximum);

	ocre_vfs_close(in);
	ocre_vfs_close(out);
	ocre_vfs_destroy(vfs);
	expect_no_files(directory);
}

static void test_killed_process(void)
{
	const char *directory = tmp_dir;
	int pipes[2];

	struct ocre_vfs *vfs = create_files(directory);

	/* Who sends, lists or opens a file removes what it left */

	for (int i = 0; i < 3; i++) {
		pid_t pid = start_reader(directory, pipes);
		struct ocre_vfs_file *file = open_topic(vfs, "a", OCRE_VFS_WRITE);

		TEST_ASSERT_NOT_NULL(file);
		TEST_ASSERT_EQUAL_INT(1, count_topics(vfs));

		if (i != 1) {
			ocre_vfs_close(file);
			TEST_ASSERT_EQUAL_INT(1, count_topics(vfs));
		}

		TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
		TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, NULL, 0));
		other_process = 0;

		if (i == 0) {
			TEST_ASSERT_EQUAL_INT(0, count_topics(vfs));
		} else {
			if (i == 2) {
				file = open_topic(vfs, "b", OCRE_VFS_WRITE);
				TEST_ASSERT_NOT_NULL(file);
			} else {
				TEST_ASSERT_EQUAL_INT(1, write_topic(file, "x", 1));
			}
			ocre_vfs_close(file);
		}

		expect_no_files(directory);
		close(pipes[0]);
		close(pipes[1]);
	}

	ocre_vfs_destroy(vfs);
}

#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_wrong_paths);
	RUN_TEST(test_contexts);
	RUN_TEST(test_wake_up);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_many_senders);
	RUN_TEST(test_open_and_list);
#ifndef MESSAGES_IN_MEMORY
	RUN_TEST(test_from_processes);
	RUN_TEST(test_stopped_process);
	RUN_TEST(test_killed_process);
	RUN_TEST(test_small_pipe);
#endif

	return UNITY_END();
}
