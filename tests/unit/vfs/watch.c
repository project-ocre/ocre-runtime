/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The thread that waits for the files of the host, with pipes */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <time.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <sys/wait.h>
#endif
#include <unistd.h>

#include <unity.h>

#include "../../../src/vfs/vfs_container.h"

#include "fail_alloc.h"
#include "files.h"
#include "make_pipe.h"
#include "mounted.h"
#include "shared_time.h"
#include "skipped.h"
#include "worker.h"

/* Each of them has a thread, which needs a stack */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define FILES 4
#else
#define FILES 8
#endif

/* Only clang has this */
#ifndef __has_feature
#define __has_feature(x) 0
#endif

static int fail_poll;	      /* Atomic. The error of the next poll() of the thread of the driver */
static bool fail_poll_always; /* Atomic. And of all the ones after it */
static int fail_many;	      /* Atomic. More files than this are too many for the system */
static int many_failed;	      /* Atomic. How often this happened */
static int fail_thread;	      /* The next thread cannot be created */
static int fail_event;
static int fail_alloc_in_thread; /* Atomic. Which allocation of the next thread of the driver fails */
static int failing_threads;	 /* Atomic. How many threads were started like this */
static int driver_threads;	 /* Atomic. How many threads the driver started */
static pthread_t test_thread;
static bool starting_worker; /* Only for the thread of the test */

int __real_poll(struct pollfd *fds, nfds_t count, int timeout);
#ifdef __ZEPHYR__
/* Ocre does not use the one of POSIX there */
#define __real_eventfd __real_zvfs_eventfd
#define __wrap_eventfd __wrap_zvfs_eventfd
#endif
int __real_eventfd(unsigned int value, int flags);
int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg);

int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	/* The one of the thread is the only one that waits forever */

	const int fail = __atomic_load_n(&fail_poll, __ATOMIC_SEQ_CST);

	if (timeout < 0 && fail) {
		if (!__atomic_load_n(&fail_poll_always, __ATOMIC_SEQ_CST)) {
			__atomic_store_n(&fail_poll, 0, __ATOMIC_SEQ_CST);
		}

		errno = fail;
		return -1;
	}

	const int max = __atomic_load_n(&fail_many, __ATOMIC_SEQ_CST);

	if (max && count > (nfds_t)max) {
		__atomic_add_fetch(&many_failed, 1, __ATOMIC_SEQ_CST);
		errno = ENOMEM;
		return -1;
	}

	return __real_poll(fds, count, timeout);
}

int __wrap_eventfd(unsigned int value, int flags)
{
	if (fail_event) {
		errno = EMFILE;
		return -1;
	}

	return __real_eventfd(value, flags);
}

static void *(*thread_function)(void *);

static void *failing_thread(void *arg)
{
	fail_alloc_start(__atomic_load_n(&fail_alloc_in_thread, __ATOMIC_SEQ_CST));

	return thread_function(arg);
}

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg)
{
	/* The workers of the test are not the thread of the driver */

	if (pthread_equal(pthread_self(), test_thread) && starting_worker) {
		return __real_pthread_create(thread, attr, function, arg);
	}

	if (fail_thread) {
		return EAGAIN;
	}

	__atomic_add_fetch(&driver_threads, 1, __ATOMIC_SEQ_CST);

	if (__atomic_load_n(&fail_alloc_in_thread, __ATOMIC_SEQ_CST)) {
		__atomic_add_fetch(&failing_threads, 1, __ATOMIC_SEQ_CST);
		thread_function = function;
		function = failing_thread;
	}

	return __real_pthread_create(thread, attr, function, arg);
}

static void start_worker(struct worker *worker, int (*function)(void *arg), void *arg)
{
	starting_worker = true;
	worker_start(worker, function, arg);
	starting_worker = false;
}

/* A driver with a pipe for each file. It can be read if there is something in it. */

struct pipe_file {
	int fds[2];
	int64_t timeout __attribute__((aligned(8))); /* What the last poll() returned. Atomic also with 32 bits. */
};

static struct pipe_file pipes[FILES];
static int next_pipe;

static int pipe_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	TEST_ASSERT_LESS_THAN_INT(FILES, next_pipe);
	file->data = &pipes[next_pipe++];
	shared_time_set(&((struct pipe_file *)file->data)->timeout, 0);

	make_pipe(((struct pipe_file *)file->data)->fds);

	return 0;
}

static void pipe_close(struct ocre_vfs_file *file)
{
	const struct pipe_file *data = file->data;

	ocre_vfs_unwatch(file);
	close(data->fds[0]);
	close(data->fds[1]);
}

static ssize_t pipe_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct pipe_file *data = file->data;
	struct pollfd pfd = {.fd = data->fds[0], .events = POLLIN};

	return __real_poll(&pfd, 1, 0) > 0 ? read(data->fds[0], buffer, size) : -EAGAIN;
}

static int pipe_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct pipe_file *data = file->data;
	struct pollfd pfd = {.fd = data->fds[0], .events = POLLIN};

	if (__real_poll(&pfd, 1, 0) > 0) {
		return OCRE_VFS_READ;
	}

	ocre_vfs_watch(file, data->fds[0], OCRE_VFS_READ, timeout);
	shared_time_set(&data->timeout, *timeout);

	return 0;
}

static const struct ocre_vfs_driver pipe_driver = {
	.name = "watched",
	.open = pipe_open,
	.close = pipe_close,
	.read = pipe_read,
	.poll = pipe_poll,
};

static int fds_before;

static void wait_for_threads(int count)
{
	for (int i = 0; i < 500 && worker_count_threads() != count; i++) {
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_INT(count, worker_count_threads());
}

/* The last poll() of the driver for this file got this time limit */

static void wait_for_timeout(struct pipe_file *data, int64_t timeout)
{
	for (int i = 0; i < 500 && shared_time_get(&data->timeout) != timeout; i++) {
		usleep(10000);
	}

	TEST_ASSERT_TRUE(shared_time_get(&data->timeout) == timeout);
}

/* The thread of the driver was started since then, and not more than once each second. A slow machine can need longer
 * than one second for a part of a test. */

static void check_driver_threads(int64_t since)
{
	const int threads = __atomic_load_n(&driver_threads, __ATOMIC_SEQ_CST);
	const int seconds = (int)((ocre_vfs_now() - since) / 1000000000);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(1, threads);
	TEST_ASSERT_LESS_OR_EQUAL_INT(1 + seconds, threads);
}

static int threads_before;

void setUp(void)
{
	next_pipe = 0;
	fds_before = count_open_fds();
	threads_before = worker_count_threads();
	TEST_ASSERT_TRUE(mounted_create("watched"));
}

void tearDown(void)
{
	fail_thread = fail_event = 0;
	__atomic_store_n(&fail_poll_always, false, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_poll, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_many, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_alloc_in_thread, 0, __ATOMIC_SEQ_CST);
	mounted_destroy();

	/* Without files, there is no thread and no event */

	wait_for_threads(threads_before);
	TEST_ASSERT_EQUAL_INT(fds_before, count_open_fds());
}

static int read_one(void *file)
{
	char byte;

	return (int)ocre_vfs_read(file, &byte, 1, 0, false, NULL);
}

static void send_byte(const struct ocre_vfs_file *file)
{
	TEST_ASSERT_EQUAL_INT(1, write(((struct pipe_file *)file->data)->fds[1], "x", 1));
}

/* Waits until the thread notifies. Returns how long it took, in ms. */

static int check_wakes_up(struct ocre_vfs_file *file)
{
	struct worker worker;

	start_worker(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	const int64_t start = ocre_vfs_now();

	send_byte(file);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));

	return (int)((ocre_vfs_now() - start) / 1000000);
}

static void test_wakes_up(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);

	/* Without the thread, it would take up to one second */

	for (int i = 0; i < 5; i++) {
		TEST_ASSERT_LESS_THAN_INT(800, check_wakes_up(file));
	}

	TEST_ASSERT_TRUE(pipes[0].timeout == OCRE_VFS_FOREVER);
	ocre_vfs_close(file);
}

static void test_several_files(void)
{
	struct ocre_vfs_file *files[FILES];
	struct worker workers[FILES];

	for (int i = 0; i < FILES; i++) {
		files[i] = mounted_file(OCRE_VFS_READ, false);

		/* The thread also uses it, as in the runtime engine */

		ocre_vfs_get(files[i]);
		start_worker(&workers[i], read_one, files[i]);
	}

	for (int i = 0; i < FILES; i++) {
		TEST_ASSERT_TRUE(worker_wait_blocked(&workers[i]));
	}

	/* One thread for all of them */

	TEST_ASSERT_EQUAL_INT(threads_before + FILES + 1, worker_count_threads());

	/* In another order. Also close some while the thread waits for them. */

	for (int i = FILES - 1; i >= 0; i--) {
		if (i % 2) {
			send_byte(files[i]);
			TEST_ASSERT_EQUAL_INT(1, worker_join(&workers[i]));
			ocre_vfs_close(files[i]);
		} else {
			ocre_vfs_close(files[i]);
			TEST_ASSERT_EQUAL_INT(-EBADF, worker_join(&workers[i]));
		}

		ocre_vfs_put(files[i]);
	}
}

/* Another call replaces the file descriptor */

static void test_replace(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	int64_t timeout = OCRE_VFS_FOREVER;
	int other[2];

	make_pipe(other);
	ocre_vfs_watch(file, pipes[0].fds[0], OCRE_VFS_READ, &timeout);

	/* A pipe can always be written. This happens at once. */

	uint32_t generation = ocre_vfs_generation(mounted_vfs);

	ocre_vfs_watch(file, other[1], OCRE_VFS_WRITE, &timeout);

	/* Once because of the new descriptor, see test_shared(), and once because it can be written */

	for (int i = 0; i < 500 && ocre_vfs_generation(mounted_vfs) != generation + 2; i++) {
		usleep(10000);
	}

	TEST_ASSERT_EQUAL_UINT32(generation + 2, ocre_vfs_generation(mounted_vfs));

	/* Only once: after this, nobody is interested in it */

	generation = ocre_vfs_generation(mounted_vfs);
	send_byte(file);
	usleep(20000);
	TEST_ASSERT_EQUAL_INT(generation, ocre_vfs_generation(mounted_vfs));

	/* It does not matter if there is none */

	ocre_vfs_unwatch(file);
	ocre_vfs_unwatch(file);
	close(other[0]);
	close(other[1]);
	ocre_vfs_close(file);
}

/* Several threads can wait for the same file, for different events. What one of them does not need anymore can be what
 * another one waits for. */

static void test_shared(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	int64_t timeout = OCRE_VFS_FOREVER;
	int ends[2], other[2];
	char data[4096] = "";

	/* None of the events can happen here */

	make_connection(ends);
	never_wait(ends);
	make_pipe(other);

	while (write(ends[0], data, sizeof(data)) > 0) {
	}

	const uint32_t generation = ocre_vfs_generation(mounted_vfs);

	ocre_vfs_watch(file, ends[0], OCRE_VFS_READ, &timeout);
	ocre_vfs_watch(file, ends[0], OCRE_VFS_READ | OCRE_VFS_WRITE, &timeout);
	ocre_vfs_watch(file, ends[0], OCRE_VFS_READ | OCRE_VFS_WRITE, &timeout);
	TEST_ASSERT_EQUAL_UINT32(generation, ocre_vfs_generation(mounted_vfs));

	/* The driver sees that it can be written now, before the thread does. Who waits for this has to look again. */

	ocre_vfs_watch(file, ends[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_EQUAL_UINT32(generation + 1, ocre_vfs_generation(mounted_vfs));
	ocre_vfs_watch(file, ends[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_EQUAL_UINT32(generation + 1, ocre_vfs_generation(mounted_vfs));
	ocre_vfs_watch(file, other[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_EQUAL_UINT32(generation + 2, ocre_vfs_generation(mounted_vfs));

	ocre_vfs_close(file);

	for (int i = 0; i < 2; i++) {
		close(ends[i]);
		close(other[i]);
	}
}

/* If there are not enough resources, the core asks the driver often enough */

static void check_fallback(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	const int took = check_wakes_up(file);

	TEST_ASSERT_LESS_THAN_INT(800, took);
	TEST_ASSERT_TRUE(pipes[next_pipe - 1].timeout <= 20000000);
	ocre_vfs_close(file);
}

static void test_no_thread(void)
{
	fail_thread = 1;

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	int64_t timeout = OCRE_VFS_FOREVER;

	ocre_vfs_watch(file, pipes[0].fds[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_TRUE(timeout == 20000000);

	/* A shorter one does not change */

	timeout = 5;
	ocre_vfs_watch(file, pipes[0].fds[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_TRUE(timeout == 5);
	ocre_vfs_close(file);
}

static void test_no_event(void)
{
	fail_event = 1;
	check_fallback();
}

static void test_no_memory(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	int64_t timeout = OCRE_VFS_FOREVER;

	fail_alloc_start(1);
	ocre_vfs_watch(file, pipes[0].fds[0], OCRE_VFS_READ, &timeout);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_TRUE(timeout == 20000000);
	ocre_vfs_close(file);
}

/* The thread itself fails. It wakes up everybody, and who still waits looks by itself from time to time. */

static void test_thread_fails(void)
{
	for (int i = 0; i < 4; i++) {
		struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
		const int alloc = i < 2 ? i + 1 : 0;
		const bool interrupted = i == 2;

		__atomic_store_n(&failing_threads, 0, __ATOMIC_SEQ_CST);
		__atomic_store_n(&driver_threads, 0, __ATOMIC_SEQ_CST);
		__atomic_store_n(&fail_alloc_in_thread, alloc, __ATOMIC_SEQ_CST);

		/* The first one is not a failure */

		__atomic_store_n(&fail_poll, interrupted ? EINTR : i == 3 ? ENOMEM : 0, __ATOMIC_SEQ_CST);

		struct worker worker;
		const int64_t start = ocre_vfs_now();

		start_worker(&worker, read_one, file);

		/* After a failure, the thread is gone, and the file is looked at from time to time. An interrupted
		 * thread is still there, with the worker. */

		if (interrupted) {
			for (int n = 0; n < 500 && __atomic_load_n(&fail_poll, __ATOMIC_SEQ_CST); n++) {
				usleep(10000);
			}
		} else {
			wait_for_timeout(&pipes[next_pipe - 1], 20000000);
		}

		wait_for_threads(threads_before + (interrupted ? 2 : 1));
		TEST_ASSERT_EQUAL_INT(0, __atomic_load_n(&fail_poll, __ATOMIC_SEQ_CST));
		TEST_ASSERT_TRUE(!alloc == !__atomic_load_n(&failing_threads, __ATOMIC_SEQ_CST));

		/* A thread that fails again and again without a pause would use the whole processor */

		check_driver_threads(start);

		if (interrupted) {
			wait_for_timeout(&pipes[next_pipe - 1], OCRE_VFS_FOREVER);
		}

		__atomic_store_n(&fail_alloc_in_thread, 0, __ATOMIC_SEQ_CST);

		/* If nobody looked at the file, this would not end */

		send_byte(file);
		TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
		ocre_vfs_close(file);
		wait_for_threads(threads_before);
	}
}

/* While the thread cannot work, it is not started for each file that waits */

static void test_thread_keeps_failing(void)
{
	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	struct worker worker;

	__atomic_store_n(&driver_threads, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_poll_always, true, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_poll, ENOMEM, __ATOMIC_SEQ_CST);

	const int64_t start = ocre_vfs_now();

	start_worker(&worker, read_one, file);
	usleep(300000);
	check_driver_threads(start);
	wait_for_timeout(&pipes[0], 20000000);

	/* It is tried again after one second */

	for (int i = 0; i < 500 && __atomic_load_n(&driver_threads, __ATOMIC_SEQ_CST) < 2; i++) {
		usleep(10000);
	}

	TEST_ASSERT_GREATER_OR_EQUAL_INT(2, __atomic_load_n(&driver_threads, __ATOMIC_SEQ_CST));
	check_driver_threads(start);

	send_byte(file);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ocre_vfs_close(file);
}

/* The system cannot wait for so many files. Then some of them look from time to time. */

static void test_too_many_files(void)
{
	struct ocre_vfs_file *files[3];
	struct worker workers[3];

	/* The event of the thread is one of them */

	__atomic_store_n(&many_failed, 0, __ATOMIC_SEQ_CST);
	__atomic_store_n(&fail_many, 2, __ATOMIC_SEQ_CST);

	for (int i = 0; i < 3; i++) {
		files[i] = mounted_file(OCRE_VFS_READ, false);
		start_worker(&workers[i], read_one, files[i]);
	}

	usleep(500000);

	/* It does not try again all the time */

	const int failed = __atomic_load_n(&many_failed, __ATOMIC_SEQ_CST);

	TEST_ASSERT_GREATER_THAN_INT(0, failed);
	TEST_ASSERT_LESS_THAN_INT(10, failed);

	for (int i = 0; i < 3; i++) {
		const int64_t start = ocre_vfs_now();

		send_byte(files[i]);
		TEST_ASSERT_EQUAL_INT(1, worker_join(&workers[i]));
		TEST_ASSERT_LESS_THAN_INT(800, (int)((ocre_vfs_now() - start) / 1000000));
		ocre_vfs_close(files[i]);
	}
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* A new process has a copy of the memory, but not the threads. It is the same in NuttX, where all the programs have the
 * same variables: the thread of a program that was killed is gone, and the next program has the variables. */

static void test_other_program(void)
{
#if __has_feature(thread_sanitizer)
	TEST_IGNORE_MESSAGE("The thread sanitizer does not support new processes here");
#endif

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);
	struct worker worker;
	int status;

	start_worker(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	const pid_t pid = fork();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		alarm(10);
		ocre_vfs_forget();
		test_thread = pthread_self();

		struct ocre_vfs_file *other = mounted_file(OCRE_VFS_READ, false);
		const bool fast = check_wakes_up(other) < 800 && pipes[1].timeout == OCRE_VFS_FOREVER;

		ocre_vfs_close(other);
		_exit(!fast);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	send_byte(file);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ocre_vfs_close(file);
	TEST_ASSERT_EQUAL_INT(0, status);
}
#else
SKIPPED_TEST(test_other_program, "A board has no fork()")
#endif

static int open_and_close(void *arg)
{
	struct ocre_vfs_file *file = arg;
	int64_t timeout;

	for (int i = 0; i < 2000; i++) {
		ocre_vfs_poll(file, &timeout);
		ocre_vfs_unwatch(file);
	}

	return 0;
}

static void test_stress(void)
{
	struct ocre_vfs_file *files[4];
	struct worker workers[4];

	for (int i = 0; i < 4; i++) {
		files[i] = mounted_file(OCRE_VFS_READ, false);
		start_worker(&workers[i], open_and_close, files[i]);
	}

	for (int i = 0; i < 4; i++) {
		worker_join(&workers[i]);
		ocre_vfs_close(files[i]);
	}
}

/* The thread sanitizer starts a thread of its own together with the first one. The tests count the threads, so they
 * also have to wait until the system has removed this one, which can be a moment after pthread_join().
 */

#ifdef __linux__
static void *get_id(void *arg)
{
	*(long *)arg = syscall(SYS_gettid);

	return NULL;
}

static bool start_first_thread(void)
{
	long id;
	char path[64];
	pthread_t thread;

	if (pthread_create(&thread, NULL, get_id, &id) || pthread_join(thread, NULL)) {
		return false;
	}

	snprintf(path, sizeof(path), "/proc/self/task/%ld", id);

	while (!access(path, F_OK)) {
		usleep(1000);
	}

	return true;
}
#else
static bool start_first_thread(void)
{
	return true;
}
#endif

int main(void)
{
	test_thread = pthread_self();

	if (!start_first_thread()) {
		return 1;
	}

	/* Not with an assertion, which needs a test that it can end */

	if (ocre_vfs_register_driver(&pipe_driver)) {
		return 1;
	}

	UNITY_BEGIN();
	RUN_TEST(test_wakes_up);
	RUN_TEST(test_several_files);
	RUN_TEST(test_replace);
	RUN_TEST(test_shared);
	RUN_TEST(test_no_thread);
	RUN_TEST(test_no_event);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_thread_fails);
	RUN_TEST(test_thread_keeps_failing);
	RUN_TEST(test_too_many_files);
	RUN_TEST(test_stress);
	RUN_TEST(test_other_program);

	return UNITY_END();
}
