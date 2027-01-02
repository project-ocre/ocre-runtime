/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The logs of a container and who is attached to it, as in the firmware: the log is in RAM, and there is no terminal of
 * an operating system. The platform for Linux does not have this, so this program builds container.c again.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ocre/platform/local.h>
#include <ocre/platform/memory.h>

#include "../../../src/ocre/container.h"
#include "error_check.h"
#include "fake_stream.h"
#include "make_pipe.h"
#include "ocre_fixture.h"
#include "paste.h"
#include "shared_time.h"
#include "skipped.h"
#include "take_fd.h"
#include "thread_value.h"

#define CTRL_C "\x03"
#define CTRL_D "\x04"
#define CTRL_X "\x18"

/* The user has a keyboard, and sees two different streams */

static int keyboard[2];
static int screen[2];
static int errors[2];

static void open_pipe(int ends[2])
{
	make_short_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
}

/* For a long text */
static void open_keyboard(int ends[2])
{
	make_pipe_with_space(ends, KEYBOARD_SIZE);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
}

static void close_pipe(int ends[2])
{
	close(ends[0]);
	close(ends[1]);
}

static void type(const char *keys)
{
	TEST_ASSERT_EQUAL_INT(strlen(keys), write(keyboard[1], keys, strlen(keys)));
}

/* Wait until exactly this arrives */
static void expect(int fd, const char *text)
{
	char data[1024];
	size_t len = 0;

	for (int i = 0; i < 5000 && len < strlen(text); i++) {
		ssize_t n = read(fd, data + len, sizeof(data) - 1 - len);
		if (n > 0) {
			len += n;
		} else {
			usleep(1000);
		}
	}

	data[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(text, data);
}

/* A container that writes each time that a part of its log is printed, so its log never ends */

#define PRINT_LIMIT 1000

static sem_t wake_up;

/* A thread is interrupted between reading the number of the file and writing to it */

static bool hold_write;
static sem_t write_begins;

/* As if there was no space in the file */
static int full;

static const struct fake_container *busy;
static int printed;

/* How often something was written to the screen */
static atomic_int screen_writes;

/* The end where Ocre writes the input of the last container, and how much it takes from Ocre. Negative for no limit. */
static atomic_int input_end;
static atomic_int input_space;
static atomic_size_t input_size; /* What the pipe should have on Zephyr */

/* If this is true, the time is now_ms, and only changes when the test says it */
static atomic_bool is_frozen;
static int64_t now_ms; /* Only with the functions of shared_time.h */

/* How often somebody who is attached has waited, and how often although there were keys of the first user */
static atomic_int waits, long_waits;

int __real_ocre_platform_local_pipe(int ends[2], size_t size);

int __wrap_ocre_platform_local_pipe(int ends[2], size_t size)
{
	const int rc = __real_ocre_platform_local_pipe(ends, size);

	input_end = rc ? -1 : ends[1];
	input_size = size;

	return rc;
}

int __real_clock_gettime(clockid_t clock, struct timespec *ts);

int __wrap_clock_gettime(clockid_t clock, struct timespec *ts)
{
	if (is_frozen && clock == CLOCK_MONOTONIC) {
		const int64_t now = shared_time_get(&now_ms);

		*ts = (struct timespec){.tv_sec = now / 1000, .tv_nsec = now % 1000 * 1000000};
		return 0;
	}

	return __real_clock_gettime(clock, ts);
}

int __real_usleep(useconds_t us);

int __wrap_usleep(useconds_t us)
{
	/* This is the one of who is attached */

	if (us == 50000) {
		waits++;
		long_waits += count_unread(keyboard) > 0;
	}

	return __real_usleep(us == 50000 && is_frozen ? 1000 : us);
}

ssize_t __real_write(int fd, const void *data, size_t size);

ssize_t __wrap_write(int fd, const void *data, size_t size)
{
	screen_writes += fd == screen[1];

	if (fd == input_end && input_space >= 0) {
		const size_t space = input_space;

		if (!space) {
			errno = EAGAIN;
			return -1;
		}

		const ssize_t len = __real_write(fd, data, size < space ? size : space);

		input_space -= len > 0 ? len : 0;

		return len;
	}

	if (full >= 0 && fd == full) {
		errno = ENOSPC;
		return -1;
	}

	if (busy && fd == screen[1]) {
		if (++printed > PRINT_LIMIT) {
			errno = EPIPE;
			return -1;
		}

		fake_stream_write(busy, 1, "more\n");
	}

	if (fd == screen[1] && __atomic_exchange_n(&hold_write, false, __ATOMIC_SEQ_CST)) {
		sem_post(&write_begins);
		sem_wait(&wake_up);
	}

	const ssize_t len = __real_write(fd, data, size);

	keys_moved(fd, 1, len);

	return len;
}

ssize_t __real_read(int fd, void *data, size_t size);

ssize_t __wrap_read(int fd, void *data, size_t size)
{
	const ssize_t len = __real_read(fd, data, size);

	keys_moved(fd, 0, len);

	return len;
}

static atomic_bool pthread_create_fails;

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg);

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg)
{
	return pthread_create_fails ? EAGAIN : __real_pthread_create(thread, attr, func, arg);
}

/* The thread that starts a container only gets the mutex back when wake_up is posted */
static thread_value late;

int __real_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);

int __wrap_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
	const int rc = __real_pthread_cond_wait(cond, mutex);

	if (thread_value_get(&late)) {
		thread_value_set(&late, 0);
		pthread_mutex_unlock(mutex);
		sem_wait(&wake_up);
		pthread_mutex_lock(mutex);
	}

	return rc;
}

static int late_start_worker(void *container)
{
	thread_value_set(&late, 1);

	return ocre_container_start(container, NULL);
}

static void expect_nothing(int fd)
{
	char data[16];

	TEST_ASSERT_EQUAL_INT(-1, read(fd, data, sizeof(data)));
}

void setUp(void)
{
	ignore_sigpipe();
	busy = NULL;
	full = -1;
	printed = 0;
	fake_stream_reset();
	pthread_create_fails = false;
	is_frozen = false;
	input_end = input_space = -1;
	screen_writes = waits = long_waits = 0;
	sem_init(&wake_up, 0, 0);
	open_keyboard(keyboard);
	count_keys(0, keyboard);
	count_keys(1, NULL);
	open_pipe(screen);
	open_pipe(errors);
	ocre_fixture_set_up();
}

void tearDown(void)
{
	fake_stream_fails = false;
	pthread_create_fails = false;
	sem_post(&wake_up);

	/* The checks of the fixture end this function after a test that failed, so close everything before them */

	ocre_deinitialize();
	close_pipe(keyboard);
	close_pipe(screen);
	close_pipe(errors);
	ocre_fixture_tear_down();
}

/* Logs */

static int logs(struct ocre_container *container)
{
	return ocre_container_logs(container, false, -1, screen[1], errors[1], NULL);
}

static int follow_worker(void *container)
{
	return ocre_container_logs(container, true, keyboard[0], screen[1], errors[1], NULL);
}

static void test_logs(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "out\n");
	fake_stream_write(f, 2, "err\n");
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	/* Everything again, also after it exits */

	fake_stream_write(f, 1, "more\n");
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\nmore\n");
	expect(errors[0], "err\n");
}

/* Without follow, the logs are what the container has written until now */
static void test_logs_of_a_busy_container(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "out\n");

	busy = f;
	const int rc = logs(container);
	busy = NULL;

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(1, printed);
	expect(screen[0], "out\n");

	finish_container(container, f);
}

static void test_logs_of_the_last_start(void)
{
	struct ocre_container *container = create_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	fake_stream_write(f, 1, "first\n");
	finish_container(container, f);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	fake_stream_write(f, 1, "second\n");
	finish_container(container, f);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "second\n");
}

static int logs_worker(void *container)
{
	return logs(container);
}

static void test_logs_full(void)
{
	char expected[1024] = "";
	size_t len = 0;
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	/* The oldest output is dropped. Only the end of the last lines is sure to be there. */

	for (int i = 0; i < 200; i++) {
		char line[16];

		snprintf(line, sizeof(line), "line %d\n", i);
		fake_stream_write(f, 1, line);
	}

	finish_container(container, f);

	/* Not every system has a pipe that is large enough for all of it */

	worker_start(&worker, logs_worker, container);

	while (!strstr(expected, "line 199\n")) {
		struct pollfd pfd = {.fd = screen[0], .events = POLLIN};

		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 5000));
		len += read(screen[0], expected + len, sizeof(expected) - 1 - len);
	}

	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	expect_nothing(screen[0]);
	TEST_ASSERT_LESS_OR_EQUAL_INT(CONFIG_OCRE_CONTAINER_LOG_SIZE, len);
	TEST_ASSERT_NULL(strstr(expected, "line 0\n"));
	TEST_ASSERT_NOT_NULL(strstr(expected, "line 198\nline 199\n"));
}

static void test_logs_follow_until_exit(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "before\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "before\n");
	fake_stream_write(f, 2, "after\n");
	expect(errors[0], "after\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* The log has the output of all the runs, and who reads it does not have to begin again */
static void test_follow_until_the_last_restart(void)
{
	struct worker worker;
	const struct ocre_container_args args = {.restart = "on-failure:2"};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "text\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "text\n");

	for (int run = 2; run <= 3; run++) {
		struct timespec begin, end;

		clock_gettime(CLOCK_MONOTONIC, &begin);
		fake_exit(f, 1);
		fake_wait_executing(f, run);
		clock_gettime(CLOCK_MONOTONIC, &end);

		/* After 100 and 200 ms. container_restart.c checks this better, but not with the real clock. */

		TEST_ASSERT_GREATER_THAN_INT(90, (end.tv_sec - begin.tv_sec) * 1000 +
							 (end.tv_nsec - begin.tv_nsec) / 1000000);

		fake_stream_write(f, 1, "text\n");
		expect(screen[0], "text\n");
	}

	fake_exit(f, 1);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(3, f->executed);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "text\ntext\ntext\n");

	/* Only the user begins a new log */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);
	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
}

/* Nothing more fits after this, and a writer gets an error instead of waiting. Returns how much there is to read. */
static size_t fill_screen(void)
{
	char data[1024];
	size_t size = 0;

	memset(data, '.', sizeof(data));
	fcntl(screen[1], F_SETFL, O_NONBLOCK);
	for (ssize_t n; (n = write(screen[1], data, sizeof(data))) > 0;) {
		size += n;
	}

	return size;
}

/* Follow a detached container that removes itself. It has ended, but the user has not read everything yet. Returns how
 * much was written before.
 */
static size_t follow_until_blocked(struct worker *worker, struct ocre_context *in, bool auto_remove,
				   struct ocre_container **container)
{
	store_image(ocre_context_get_working_directory(in), "image.wasm", NULL);
	*container = ocre_context_create_container(
		in, "image.wasm", "c", true, &(const struct ocre_container_args){.auto_remove = auto_remove}, NULL);
	TEST_ASSERT_NOT_NULL(*container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(in, *container));

	const size_t size = fill_screen();

	fcntl(screen[1], F_SETFL, 0);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(*container, NULL));
	fake_stream_write(fake_last(), 1, "text\n");
	worker_start(worker, follow_worker, *container);
	TEST_ASSERT_TRUE(worker_wait_blocked(worker));
	fake_exit(fake_last(), 0);
	usleep(20000);

	return size;
}

static void read_screen(size_t size)
{
	char data[1024];

	while (size) {
		size -= read(screen[0], data, sizeof(data));
	}
}

static void read_all(struct worker *worker, size_t size)
{
	read_screen(size);
	expect(screen[0], "text\n");
	TEST_ASSERT_EQUAL_INT(0, worker_join(worker));
}

/* Who reads the log can be blocked for as long as the user wants. Nobody waits for it, and it still gets everything. */
static void test_remove_while_reader_is_blocked(void)
{
	for (int auto_remove = 0; auto_remove < 2; auto_remove++) {
		struct worker worker;
		struct ocre_container *container;
		const size_t size = follow_until_blocked(&worker, context, auto_remove, &container);

		if (!auto_remove) {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
		}

		while (ocre_context_get_container_by_id(context, "c", NULL)) {
			usleep(1000);
		}

		TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
		TEST_ASSERT_EQUAL_INT(-1, logs(container));
		ocre_container_release(container);
		read_all(&worker, size);
	}
}

/* The same with the whole context */
static void test_destroy_while_reader_is_blocked(void)
{
	struct worker worker;
	struct ocre_container *container;
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	const size_t size = follow_until_blocked(&worker, other, true, &container);

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	ocre_container_release(container);
	read_all(&worker, size);
}

static void test_logs_follow_until_cancelled(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "text\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "text\n");

	/* It only stops following. The container still runs. */

	type("x");
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

/* Somebody who reads from this gets an error */
static int open_unreadable(void)
{
#ifdef __ZEPHYR__
	/* Both ends of a pipe can read there */

	return take_fd();
#else
	return dup(keyboard[1]);
#endif
}

static void test_logs_follow_is_already_cancelled(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	/* It is not possible to read from this file. What there is until now is still printed. */

	const int cancelled = open_unreadable();

	fake_stream_write(f, 1, "text\n");
	ASSERT_SUCCEEDS(ocre_container_logs(container, true, cancelled, screen[1], errors[1], &error) == 1);
	expect(screen[0], "text\n");
	ASSERT_STATUS(RUNNING, container);

	/* If it does not follow the container, or this has ended, there is nothing to cancel */

	ASSERT_SUCCEEDS(ocre_container_logs(container, false, cancelled, screen[1], errors[1], &error) == 0);
	expect(screen[0], "text\n");
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, true, cancelled, screen[1], errors[1], NULL));
	expect(screen[0], "text\n");
	close(cancelled);
}

static void test_logs_until_reader_is_gone(void)
{
	int closed[2];
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	open_pipe(closed);
	close(closed[0]);
	fake_stream_write(f, 1, "text\n");

	/* For example, "head" got enough lines. This is not an error, and the container still runs. */

	ASSERT_SUCCEEDS(ocre_container_logs(container, false, -1, closed[1], errors[1], &error) == 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, true, keyboard[0], closed[1], errors[1], NULL));
	ASSERT_STATUS(RUNNING, container);

	close(closed[1]);
	finish_container(container, f);
}

static void test_logs_cannot_be_written(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "text\n");
	ASSERT_FAILS(FAILED, with_reason("Failed to write the output of the container", EBADF),
		     ocre_container_logs(container, false, -1, -1, -1, &error) == -1);
	ASSERT_FAILS(FAILED, with_reason("Failed to write the output of the container", EBADF),
		     ocre_container_logs(container, true, -1, -1, -1, &error) == -1);

	finish_container(container, f);
}

static void test_logs_without_memory(void)
{
	struct ocre_container *container = create_container("c");
	struct fake_container *f = fake_last();

	/* The container is more important than its log, which is the only allocation of the start */

	fail_alloc_start(1);
	int rc = ocre_container_start(container, NULL);
	TEST_ASSERT_TRUE(fail_alloc_stop());

	TEST_ASSERT_EQUAL_INT(0, rc);
	fake_stream_write(f, 1, "lost\n");
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);
	ASSERT_FAILS(FAILED, "Container 'c' does not have logs",
		     ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL, &error) == -1);

	finish_container(container, f);
}

static void test_explicit_output_has_no_logs(void)
{
	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "c", true,
		&(const struct ocre_container_args){.stdout_fd = screen[1], .stderr_fd = errors[1]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, fake_stream_count);
	TEST_ASSERT_EQUAL_INT(-1, logs(container));
	ASSERT_FAILS(FAILED, "Container 'c' does not have logs",
		     ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL, &error) == -1);
}

static void test_output_cannot_be_opened(void)
{
	fake_stream_fails = true;
	TEST_ASSERT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

static void test_input_cannot_be_opened(void)
{
	const struct ocre_container_args args = {.interactive = true, .stdout_fd = screen[1], .stderr_fd = errors[1]};
	int fds[256]; /* More than a board has */
	int count = 0;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);

	/* No more file descriptors */

#ifndef __ZEPHYR__
	struct rlimit old, limit;

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old));
	limit = old;
	limit.rlim_cur = count_open_fds() + 8;
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));
#endif

	while (count < 256 && (fds[count] = take_fd()) >= 0) {
		count++;
	}

	TEST_ASSERT_LESS_THAN_INT(256, count);

	const int rc = ocre_container_start(container, NULL);
	int status = -1;

	ocre_container_wait(container, &status, -1, NULL);

	while (count > 0) {
		close(fds[--count]);
	}

#ifndef __ZEPHYR__
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old));
#endif

	/* This is the same as if the runtime engine cannot execute it */

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0), status);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->executed);

	/* It can work the next time */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	finish_container(container, fake_last());
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);
}

/* In the foreground */

static void test_foreground(void)
{
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);

	/* The user sees the output immediately, and it is also in the log */

	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	TEST_ASSERT_TRUE(fake_stream_write(f, 2, "err\n"));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");
}

static int cancelled_start_worker(void *container)
{
	return ocre_container_start_and_wait(container, NULL, keyboard[0], NULL);
}

/* Who has started the container does not wait anymore, and can close the files. The container goes on, as if it was
 * detached.
 */
static void test_foreground_is_cancelled(void)
{
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	worker_start(&worker, cancelled_start_worker, container);
	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	expect(screen[0], "out\n");

	type("x");
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "more\n"));
	TEST_ASSERT_TRUE(fake_stream_write(f, 2, "err\n"));
	expect_nothing(screen[0]);
	expect_nothing(errors[0]);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\nmore\n");
	expect(errors[0], "err\n");

	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);

	/* The next time, it is for who starts it */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 2);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "again\n"));
	expect(screen[0], "again\n");
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static int write_worker(void *container);

/* The next file that is opened can have the same number. So nothing goes there after the start has returned. */
static void test_foreground_is_cancelled_during_a_write(void)
{
	struct worker worker, writer;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, sem_init(&wake_up, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, sem_init(&write_begins, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	worker_start(&worker, cancelled_start_worker, container);
	fake_wait_executing(f, 1);
	hold_write = true;
	worker_start(&writer, write_worker, f);
	sem_wait(&write_begins);

	type("x");
	usleep(100000);
	TEST_ASSERT_FALSE(__atomic_load_n(&worker.finished, __ATOMIC_SEQ_CST));
	sem_post(&wake_up);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	expect(screen[0], "text\n");
	TEST_ASSERT_EQUAL_INT(true, worker_join(&writer));

	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
	sem_destroy(&write_begins);
	sem_destroy(&wake_up);
}

/* Nobody reads the output. When nobody waits for the container anymore, it also does not wait for a reader. */
static void test_full_foreground_is_cancelled(void)
{
	struct worker worker, writer;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));

	const size_t size = fill_screen();

	worker_start(&worker, cancelled_start_worker, container);
	fake_wait_executing(f, 1);
	worker_start(&writer, write_worker, f);
	TEST_ASSERT_TRUE(worker_wait_blocked(&writer));

	type("x");
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(true, worker_join(&writer));
	read_screen(size);
	expect_nothing(screen[0]);
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "text\n");

	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
}

/* Only who starts the container chooses where it writes */
static void test_foreground_of_a_running_container(void)
{
	int other[2];
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	open_pipe(other);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);

	TEST_ASSERT_NOT_EQUAL(0, ocre_container_set_foreground(container, other[1], other[1]));
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	expect(screen[0], "out\n");
	expect_nothing(other[0]);

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	/* Then it is free for the next one */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, other[1], other[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 2);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "again\n"));
	expect(other[0], "again\n");
	expect_nothing(screen[0]);

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	close_pipe(other);
}

/* Somebody else starts it again before who started it knows that it has ended */
static void test_foreground_of_the_next_run(void)
{
	int other[2];
	struct worker first, second;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	open_pipe(other);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	worker_start(&first, late_start_worker, container);
	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&first));
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, other[1], other[1]));
	worker_start(&second, start_worker, container);
	fake_wait_executing(f, 2);

	sem_post(&wake_up);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&first));

	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "again\n"));
	expect(other[0], "again\n");
	expect_nothing(screen[0]);

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&second));
	close_pipe(other);
}

/* The output is only for the start that failed */
static void test_foreground_after_a_failed_start(void)
{
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	pthread_create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	pthread_create_fails = false;

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "This line is for the standard output\n"));
	expect_nothing(screen[0]);

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_foreground_is_closed(void)
{
	int closed[2];
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	struct fake_container *f = fake_last();

	open_pipe(closed);
	close(closed[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, closed[1], closed[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);

	/* The container is told */

	TEST_ASSERT_FALSE(fake_stream_write(f, 1, "out\n"));
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	close(closed[1]);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
}

/* As on Linux, the container gets the error, and can tell it to the user */
static void test_foreground_is_full(void)
{
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	full = screen[1];
	worker_start(&worker, start_worker, container);

	struct fake_container *f = fake_last();

	fake_wait_executing(f, 1);
	errno = 0;
	TEST_ASSERT_FALSE(fake_stream_write(f, 1, "out\n"));
	TEST_ASSERT_EQUAL_INT(ENOSPC, errno);
	fake_exit(fake_last(), 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* The runtime engine asks this before it tells why a program cannot run, because the start waits for that */
static void test_wait_for_space(void)
{
	int ends[2];
	char data[4096] = {0};
	struct worker worker;
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);
	make_short_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, ends[1], errors[1]));
	worker_start(&worker, start_worker, container);

	struct fake_container *f = fake_last();

	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(fake_stream_wait(f, 1, 0));

	while (write(ends[1], data, sizeof(data)) > 0) {
	}

	TEST_ASSERT_FALSE(fake_stream_wait(f, 1, 0));
	TEST_ASSERT_TRUE(fake_stream_wait(f, 2, 0));
	TEST_ASSERT_GREATER_THAN_INT(0, read(ends[0], data, sizeof(data)));
	TEST_ASSERT_TRUE(fake_stream_wait(f, 1, 0));
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	/* The output of a detached container is only in the log, which always has space */

	container = ocre_context_create_container(context, "image.wasm", "d", true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	f = fake_last();
	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(fake_stream_wait(f, 1, 0));
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	close(ends[0]);
	close(ends[1]);
}

/* A thread of the container that writes. The runtime engine cannot interrupt our functions, so its kill() has to wait
 * until they return. The one of the fake waits for this mutex.
 */
static int write_worker(void *container)
{
	pthread_mutex_lock(&fake.mutex);
	const bool written = fake_stream_write(container, 1, "text\n");
	pthread_mutex_unlock(&fake.mutex);

	return written;
}

static struct ocre_container *start_with_full_screen(struct worker *start, struct worker *writer, size_t *size)
{
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));
	*size = fill_screen();
	worker_start(start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(start));
	worker_start(writer, write_worker, fake_last());

	return container;
}

/* If the file does not block, the container still waits for its reader, and nothing is lost */
static void test_foreground_is_slow(void)
{
	size_t size;
	struct worker start, writer;

	start_with_full_screen(&start, &writer, &size);
	TEST_ASSERT_TRUE(worker_wait_blocked(&writer));
	read_screen(size);
	expect(screen[0], "text\n");
	TEST_ASSERT_EQUAL_INT(true, worker_join(&writer));

	fake_exit(fake_last(), 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
}

/* Nobody reads the output, and nobody will */
static void test_kill_with_blocked_foreground(void)
{
	size_t size;
	struct worker start, writer;
	struct ocre_container *container = start_with_full_screen(&start, &writer, &size);

	TEST_ASSERT_TRUE(worker_wait_blocked(&writer));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(false, worker_join(&writer));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));

	/* The text is only in the log */

	fcntl(screen[1], F_SETFL, 0);

	read_screen(size);
	expect_nothing(screen[0]);
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "text\n");
}

/* What the container reads now. There is no more after this. */
static void expect_input(const struct fake_container *f, const char *text)
{
	char data[16];

	TEST_ASSERT_EQUAL_INT(strlen(text), read(f->fds[0], data, sizeof(data)));

	if (*text) {
		TEST_ASSERT_EQUAL_MEMORY(text, data, strlen(text));
	}
}

#ifndef __ZEPHYR__
static void test_set_input(void)
{
	int next[2];
	struct stat own, first;
	struct worker worker;
	const int fds = count_open_fds();
	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "c", false,
		&(const struct ocre_container_args){.stdout_fd = screen[1], .stderr_fd = errors[1]}, NULL);
	struct fake_container *f = fake_last();

	/* At the beginning, it is the one of this program, but with another number */

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);
	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, f->fds[0]);
	TEST_ASSERT_EQUAL_INT(0, fstat(STDIN_FILENO, &own));
	TEST_ASSERT_EQUAL_INT(0, fstat(f->fds[0], &first));
	TEST_ASSERT_EQUAL_INT(own.st_ino, first.st_ino);
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 2);
	type("one\n");
	expect_input(f, "one\n");

	/* Another one while it runs. The caller can close its own file descriptor. */

	open_pipe(next);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, next[0]));
	close(next[0]);
	type("lost\n");
	TEST_ASSERT_EQUAL_INT(4, write(next[1], "two\n", 4));
	expect_input(f, "two\n");

	/* The end of the file, more than once */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, -1));
		expect_input(f, "");
	}

	/* Now nobody reads the last one anymore */

	TEST_ASSERT_EQUAL_INT(-1, write(next[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);
	close(next[1]);

	/* If it fails, nothing changes */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, next[0]));
	expect_input(f, "lost\n");

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	/* It is closed together with the container */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	ocre_container_release(container);
}
#else
SKIPPED_TEST(test_set_input, "There, Ocre reads the input itself. container_input.c tests this.")
#endif

/* A client chooses them when it starts the container. They are only for one run, and what is written is not logged. */
static int start_with(struct ocre_container *container, const int own[3], struct ocre_error *error)
{
	return ocre_container_start_with_files(container, &(const struct ocre_container_files){.own = own}, NULL, -1,
					       error);
}

#ifndef __ZEPHYR__
static void test_start_with_files(void)
{
	const int others[] = {-1, errors[1], errors[1]};
	const int own[] = {keyboard[0], screen[1], -1};
	const int invalid[] = {keyboard[0], screen[1], 1000};
	const int fds = count_open_fds();
	struct ocre_error problem = {0};
	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "c", true, &(const struct ocre_container_args){.interactive = true}, NULL);
	struct fake_container *f = fake_last();
	const int stopped_fds = count_open_fds();

	TEST_ASSERT_EQUAL_INT(0, start_with(container, own, NULL));
	type("typed");
	expect_input(f, "typed");
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	TEST_ASSERT_TRUE(fake_stream_write(f, 2, "err\n"));
	expect(screen[0], "out\n");
	expect_nothing(errors[0]);

	/* They belong to this run, also if somebody else tries to start it */

	TEST_ASSERT_NOT_EQUAL_INT(0, start_with(container, others, &problem));
	TEST_ASSERT_EQUAL_STRING("Container 'c' is already running", problem.text);
	ocre_error_clear(&problem);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	expect(screen[0], "out\n");
	expect_nothing(errors[0]);
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(stopped_fds, count_open_fds());
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);
	expect(errors[0], "err\n");

	/* The next run has its own input again, and writes to the log */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "again\n"));
	expect_nothing(screen[0]);
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "again\n");

	/* If it fails, it has none of them */

	TEST_ASSERT_NOT_EQUAL_INT(0, start_with(container, invalid, &problem));
	TEST_ASSERT_EQUAL_STRING(with_reason("Failed to use the files of the client", EBADF), problem.text);
	ocre_error_clear(&problem);
	TEST_ASSERT_EQUAL_INT(stopped_fds, count_open_fds());
	ASSERT_STATUS(EXITED, container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}
#else
SKIPPED_TEST(test_start_with_files, "There, a container cannot use the files of a client. execute.c tests the error.")
#endif

static int run_with_input(void *args)
{
	const int *input = ((void **)args)[1];
	const struct ocre_container_files files = {.input = input};

	/* The first client only knows that the container has ended when the second one has started it again */

	thread_value_set(&late, input == &keyboard[0]);

	return ocre_container_start_with_files(((void **)args)[0], &files, NULL, -1, NULL);
}

#ifndef __ZEPHYR__
/* A client gives back its input when it knows that the container has ended. It must not take the one of the next run.
 */
static void test_input_of_the_next_run(void)
{
	int next[2];
	struct worker workers[2];
	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "c", false,
		&(const struct ocre_container_args){.stdout_fd = screen[1], .stderr_fd = errors[1]}, NULL);
	struct fake_container *f = fake_last();

	open_pipe(next);

	void *first[] = {container, &keyboard[0]};
	void *second[] = {container, &next[0]};

	worker_start(&workers[0], run_with_input, first);
	fake_wait_executing(f, 1);
	fake_exit(f, 0);

	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_EXITED) {
		usleep(1000);
	}

	worker_start(&workers[1], run_with_input, second);
	fake_wait_executing(f, 2);
	sem_post(&wake_up);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[0]));
	TEST_ASSERT_EQUAL_INT(5, write(next[1], "next\n", 5));
	expect_input(f, "next\n");
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[1]));

	/* Nobody holds it anymore */

	TEST_ASSERT_EQUAL_INT(0, close(next[0]));
	TEST_ASSERT_EQUAL_INT(-1, write(next[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);
	close(next[1]);
}
#else
SKIPPED_TEST(test_input_of_the_next_run, "There, Ocre reads the input itself. container_input.c tests this.")
#endif

/* Only who attaches to a detached container can give it an input */
static void test_input_of_detached_containers(void)
{
#ifndef __ZEPHYR__
	struct stat input;
#endif
	const int fds = count_open_fds();
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_input(fake_last(), "");
#ifndef __ZEPHYR__
	/* On Zephyr, the input of the firmware is always at its end, so it is this one */

	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, fake_last()->fds[0]);
	TEST_ASSERT_EQUAL_INT(0, fstat(fake_last()->fds[0], &input));
	TEST_ASSERT_TRUE(S_ISCHR(input.st_mode));
#endif

	finish_container(container, fake_last());
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());

	container = ocre_context_create_container(context, "image.wasm", "c", true,
						  &(const struct ocre_container_args){.interactive = true}, NULL);
	TEST_ASSERT_NOT_NULL(container);

	/* It only has it while it runs */

	const int stopped_fds = count_open_fds();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, fake_last()->fds[0]);
	TEST_ASSERT_GREATER_THAN_INT(stopped_fds, count_open_fds());
#ifndef __ZEPHYR__
	TEST_ASSERT_EQUAL_INT(0, fstat(fake_last()->fds[0], &input));
	TEST_ASSERT_TRUE(S_ISFIFO(input.st_mode));
#endif
	finish_container(container, fake_last());
	TEST_ASSERT_EQUAL_INT(stopped_fds, count_open_fds());
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static void test_set_input_of_others(void)
{
	const struct ocre_container_args args = {.interactive = true};

	/* A detached container, one where the user can attach, and one with a file descriptor of the caller */

	struct ocre_container *containers[] = {
		ocre_context_create_container(context, "image.wasm", "a", true, NULL, NULL),
		ocre_context_create_container(context, "image.wasm", "b", true, &args, NULL),
		ocre_context_create_container(context, "image.wasm", "c", false,
					      &(const struct ocre_container_args){.stdin_fd = keyboard[0]}, NULL),
	};

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_NOT_NULL(containers[i]);
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(containers[i], screen[0]));
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(containers[i], -1));
	}

	fake.exit_at_once = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[2], NULL));
	TEST_ASSERT_EQUAL_INT(keyboard[0], fake_last()->fds[0]);
	type("x");
	expect_input(fake_last(), "x");
}

/* Attach */

static struct ocre_container *start_interactive(void)
{
	const struct ocre_container_args args = {.interactive = true};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, fcntl(fake_last()->fds[0], F_SETFL, O_NONBLOCK));

	return container;
}

static int attach_worker(void *container)
{
	return ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL, NULL);
}

/* The output from before is not shown. So write until something arrives, to know that it is attached. */
static void start_attach(struct worker *worker, struct ocre_container *container)
{
	char data[256];
	ssize_t len = -1;

	worker_start(worker, attach_worker, container);

	for (int i = 0; i < 5000 && len <= 0; i++) {
		fake_stream_write(fake_last(), 1, ".");
		usleep(1000);
		len = read(screen[0], data, sizeof(data));
	}

	TEST_ASSERT_GREATER_THAN_INT(0, len);

	/* The rest of them */

	fake_stream_write(fake_last(), 1, "\n");

	do {
		usleep(1000);
		len = read(screen[0], data, sizeof(data));
	} while (len <= 0 || data[len - 1] != '\n');
}

static void test_attach_output(void)
{
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "before\n");
	start_attach(&worker, container);
	fake_stream_write(f, 1, "out\n");
	fake_stream_write(f, 2, "err\n");
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_input(void)
{
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	start_attach(&worker, container);

	/* The container only gets complete lines */

	type("helo\blo");
	expect(screen[0], "helo\b \blo");
	expect_nothing(f->fds[0]);
	type("\r");
	expect(screen[0], "\n");
	expect(f->fds[0], "hello\n");

	/* The user sees the line before the answer */

	type("again\r");
	expect(f->fds[0], "again\n");
	fake_stream_write(f, 1, "answer\n");
	expect(screen[0], "again\nanswer\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_ctrl_d(void)
{
	char data[8];
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	start_attach(&worker, container);

	/* In a line, it only sends what is already there */

	type("he" CTRL_D);
	expect(f->fds[0], "he");
	type("llo\r" CTRL_D);

	/* Then the container still gets everything before the end */

	expect(f->fds[0], "llo\n");
	TEST_ASSERT_EQUAL_INT(0, fcntl(f->fds[0], F_SETFL, 0));
	TEST_ASSERT_EQUAL_INT(0, read(f->fds[0], data, sizeof(data)));

	/* It goes on, and what is typed now is lost */

	type("lost\r");
	expect(screen[0], "hello\nlost\n");
	TEST_ASSERT_EQUAL_INT(0, read(f->fds[0], data, sizeof(data)));
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* What one run did not read is not for the next one, and neither is the end */
static void test_attach_input_of_the_next_run(void)
{
	struct worker worker;
	const struct ocre_container_args args = {.interactive = true, .restart = "always"};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);
	struct fake_container *f = fake_last();
	const char *const typed[] = {CTRL_D, "unread\r", ""};

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* The restart policy starts it again, and then the user */

	for (int run = 1; run <= 3; run++) {
		fake_wait_executing(f, run);
		TEST_ASSERT_EQUAL_INT(0, fcntl(f->fds[0], F_SETFL, O_NONBLOCK));
		start_attach(&worker, container);
		expect_nothing(f->fds[0]);
		type("hello\r");
		expect(f->fds[0], "hello\n");
		expect(screen[0], "hello\n");
		type(typed[run - 1]);

		if (run == 2) {
			expect(screen[0], "unread\n");
		}

		type(CTRL_X "d");
		TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));

		if (run == 2) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		} else {
			fake_exit(f, 1);
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
}

/* Somebody pastes a long text. The container is slow, but it gets all of it. */
static void test_attach_paste(void)
{
	char *lines = ocre_platform_malloc(PASTE_SIZE);
	char *received = ocre_platform_malloc(PASTE_SIZE);
	char echo[1000];
	size_t len = 0;
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	TEST_ASSERT_TRUE(lines && received);
	start_attach(&worker, container);
	set_input_size(f->fds[0]);

	for (size_t i = 0; i < PASTE_SIZE; i++) {
		lines[i] = i % 50 == 49 ? '\r' : (char)('a' + i / 50 % 26);
	}

	TEST_ASSERT_EQUAL_INT(PASTE_SIZE, write(keyboard[1], lines, PASTE_SIZE));

	for (size_t i = 49; i < PASTE_SIZE; i += 50) {
		lines[i] = '\n';
	}

	for (int i = 0; i < 30000 && len < PASTE_SIZE; i++) {
		const size_t left = PASTE_SIZE - len;
		const ssize_t n = read(f->fds[0], received + len, left < 700 ? left : 700);

		len += n > 0 ? n : 0;
		usleep(1000);

		while (read(screen[0], echo, sizeof(echo)) > 0) {
		}
	}

	TEST_ASSERT_EQUAL_size_t(PASTE_SIZE, len);
	TEST_ASSERT_EQUAL_MEMORY(lines, received, PASTE_SIZE);
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	ocre_platform_free(lines);
	ocre_platform_free(received);
}

/* As long as there are keys, the next ones are read at once, and the user gets their echo in large parts */
static void test_attach_paste_at_once(void)
{
	char *lines = ocre_platform_malloc(AT_ONCE_SIZE);
	char *received = ocre_platform_malloc(AT_ONCE_SIZE);
	char *echo = ocre_platform_malloc(AT_ONCE_SIZE);
	size_t len = 0, echo_len = 0;
	struct worker worker;

	/* All of it fits, so that each write is for a complete part */

	close_pipe(screen);
	open_keyboard(screen);

	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	TEST_ASSERT_TRUE(lines && received && echo);

	for (size_t i = 0; i < AT_ONCE_SIZE; i++) {
		lines[i] = i % 60 == 59 ? '\r' : (char)('a' + i / 60 % 26);
	}

	start_attach(&worker, container);
	screen_writes = long_waits = 0;
	TEST_ASSERT_EQUAL_INT(AT_ONCE_SIZE, write(keyboard[1], lines, AT_ONCE_SIZE));

	for (int i = 0; i < 5000 && (len < AT_ONCE_SIZE || echo_len < AT_ONCE_SIZE); i++) {
		ssize_t n = read(f->fds[0], received + len, AT_ONCE_SIZE - len);

		len += n > 0 ? n : 0;
		n = read(screen[0], echo + echo_len, AT_ONCE_SIZE - echo_len);
		echo_len += n > 0 ? n : 0;
		usleep(1000);
	}

	printf("%d writes for the echo of %d characters\n", screen_writes, AT_ONCE_SIZE);

	for (size_t i = 59; i < AT_ONCE_SIZE; i += 60) {
		lines[i] = '\n';
	}

	TEST_ASSERT_EQUAL_size_t(AT_ONCE_SIZE, len);
	TEST_ASSERT_EQUAL_MEMORY(lines, received, AT_ONCE_SIZE);
	TEST_ASSERT_EQUAL_size_t(AT_ONCE_SIZE, echo_len);
	TEST_ASSERT_EQUAL_MEMORY(lines, echo, AT_ONCE_SIZE);

	/* One for each round. The first wait can begin in the moment when they arrive. */

	TEST_ASSERT_LESS_OR_EQUAL_INT(AT_ONCE_SIZE / 128 + 1, screen_writes);
	TEST_ASSERT_LESS_OR_EQUAL_INT(1, long_waits);
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	ocre_platform_free(lines);
	ocre_platform_free(received);
	ocre_platform_free(echo);
}

static void wait_for_rounds(void)
{
	const int before = waits;

	for (int i = 0; i < 5000 && waits < before + 20; i++) {
		usleep(1000);
	}

	TEST_ASSERT_GREATER_OR_EQUAL_INT(before + 20, waits);
}

static void wait_until_unread(const int *ends, int count)
{
	int unread = -1;

	for (int i = 0; i < 5000 && unread != count; i++) {
		usleep(1000);
		unread = count_unread(ends);
	}

	TEST_ASSERT_EQUAL_INT(count, unread);
}

/* The container takes the next characters from Ocre, and not more */
static void take(int count)
{
	input_space = count;

	for (int i = 0; i < 5000 && input_space; i++) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(0, input_space);
}

static int second_keyboard[2], second_screen[2];

static int second_attach_worker(void *container)
{
	return ocre_container_attach(container, second_keyboard[0], second_screen[1], second_screen[1], NULL, NULL);
}

/* The keys of both wait as long as the container takes something from one of them, and their lines do not get mixed */
static void test_attach_two_users(void)
{
	struct worker first, second;

	/* On Zephyr, these are the same kind of pipe, and input_end is the last one */

	open_pipe(second_keyboard);
	count_keys(1, second_keyboard);
	open_pipe(second_screen);

	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	shared_time_set(&now_ms, 1000000);
	is_frozen = true;
	TEST_ASSERT_EQUAL_size_t(1024, input_size);
	start_attach(&first, container);
	input_space = 0;
	type("first\rmore\r");
	wait_until_unread(keyboard, 5);
	take(2);

	worker_start(&second, second_attach_worker, container);
	TEST_ASSERT_EQUAL_INT(10, write(second_keyboard[1], "second\rtoo", 10));
	wait_until_unread(second_keyboard, 3);

	for (int i = 0; i < 3; i++) {
		shared_time_add(&now_ms, 900);
		take(1);
		shared_time_add(&now_ms, 99);
		wait_for_rounds();
		wait_until_unread(keyboard, 5);
		wait_until_unread(second_keyboard, 3);
	}

	/* There is the rest of the line now, and then both can send more */

	input_space = -1;
	wait_until_unread(keyboard, 0);
	wait_until_unread(second_keyboard, 0);
	TEST_ASSERT_EQUAL_INT(1, write(second_keyboard[1], "\r", 1));

	char data[64] = "";
	size_t len = 0;

	for (int i = 0; i < 5000 && len < strlen("first\nsecond\nmore\ntoo\n"); i++) {
		const ssize_t n = read(f->fds[0], data + len, sizeof(data) - 1 - len);

		len += n > 0 ? n : 0;
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_size_t(strlen("first\nsecond\nmore\ntoo\n"), len);
	TEST_ASSERT_EQUAL_INT(0, strncmp(data, "first\n", 6));
	TEST_ASSERT_NOT_NULL(strstr(data, "\nsecond\n"));
	TEST_ASSERT_NOT_NULL(strstr(data, "\nmore\n"));
	TEST_ASSERT_NOT_NULL(strstr(data, "\ntoo\n"));

	/* If the container takes nothing for one second, the next keys are read. Who leaves does not stop the others.
	 */

	input_space = 0;
	type("line\r");
	wait_until_unread(keyboard, 0);
	take(2);
	TEST_ASSERT_EQUAL_INT(5, write(second_keyboard[1], "next\r", 5));
	wait_until_unread(second_keyboard, 0);
	type(CTRL_X "d");
	shared_time_add(&now_ms, 999);
	wait_for_rounds();
	wait_until_unread(keyboard, 2);
	shared_time_add(&now_ms, 1);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&first));
	input_space = -1;
	expect(f->fds[0], "linext\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&second));
	close_pipe(second_keyboard);
	close_pipe(second_screen);
}

static void test_attach_container_does_not_read(void)
{
	char data[4096];
	size_t total = 0;
	struct worker worker;
	bool is_inherited[256];

	for (int fd = 0; fd < 256; fd++) {
		is_inherited[fd] = fcntl(fd, F_GETFL) >= 0;
	}

	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	/* Fill the input from the other side, so that there is no room for the line */

	memset(data, 'x', sizeof(data));

	for (int fd = 0; fd < 256; fd++) {
		/* Only the end of Ocre does not block and is for writing to a pipe. What this program has got from
		 * others does not count.
		 */

		const int flags = fcntl(fd, F_GETFL);

		if (flags < 0 || !(flags & O_NONBLOCK) || is_inherited[fd]) {
			continue;
		}

#ifdef __ZEPHYR__
		/* There, both ends can read and write */

		if (fd == f->fds[0]) {
			continue;
		}
#else
		struct stat st;

		if ((flags & O_ACCMODE) != O_WRONLY || fstat(fd, &st) || !S_ISFIFO(st.st_mode)) {
			continue;
		}
#endif

		ssize_t n;
		while ((n = write(fd, data, sizeof(data))) > 0 || (n = write(fd, data, 1)) > 0) {
			total += n;
		}
	}

	TEST_ASSERT_GREATER_THAN_size_t(0, total);

	start_attach(&worker, container);
	type("line\r");
	expect(screen[0], "line\n");

	/* What is typed in the meantime is lost after a moment, but the line arrives when the container reads again,
	 * and so does the end
	 */

	type("lost" CTRL_D "lost");

	do {
		usleep(1000);
	} while (count_unread(keyboard));

	expect_nothing(screen[0]);

	while (total) {
		ssize_t n = read(f->fds[0], data, total < sizeof(data) ? total : sizeof(data));
		TEST_ASSERT_GREATER_THAN_INT(0, n);
		total -= n;
	}

	expect(f->fds[0], "line\n");
	TEST_ASSERT_EQUAL_INT(0, fcntl(f->fds[0], F_SETFL, 0));
	TEST_ASSERT_EQUAL_INT(0, read(f->fds[0], data, sizeof(data)));

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_not_interactive(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	start_attach(&worker, container);
	type("ignored\r");
	usleep(100000);
	expect_nothing(screen[0]);

	/* This still works */

	type(CTRL_X "d");
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));

	finish_container(container, f);
}

static void test_attach_leave(void)
{
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	start_attach(&worker, container);
	type(CTRL_X "d");
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);

	/* And come back */

	start_attach(&worker, container);
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_user_is_gone(void)
{
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	const int gone = open_unreadable();

	TEST_ASSERT_EQUAL_INT(1, ocre_container_attach(container, gone, screen[1], errors[1], NULL, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_attach(container, gone, screen[1], errors[1], "", NULL));
	close(gone);
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static int attach_raw_worker(void *container)
{
	return ocre_container_attach(container, keyboard[0], screen[1], errors[1], "", NULL);
}

/* The input is not a terminal, so everything is for the container */
static void test_attach_raw(void)
{
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	type("a" CTRL_X "d" CTRL_C "b");
	worker_start(&worker, attach_raw_worker, container);
	expect(f->fds[0], "a" CTRL_X "d" CTRL_C "b");
	type("\r");
	expect(f->fds[0], "\r");
	expect_nothing(screen[0]);
	TEST_ASSERT_EQUAL_INT(0, f->killed);

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_ctrl_c(void)
{
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	start_attach(&worker, container);
	type(CTRL_C);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	ASSERT_EXIT_CODE(0, container);
}

static void test_attach_until_the_last_restart(void)
{
	struct worker worker;
	const struct ocre_container_args args = {.restart = "always"};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	struct fake_container *f = fake_last();

	start_attach(&worker, container);

	for (int run = 2; run <= 3; run++) {
		fake_exit(f, 1);
		fake_wait_executing(f, run);
		fake_stream_write(f, 1, "text\n");
		expect(screen[0], "text\n");
	}

	/* While it waits to start again, this also ends it */

	fake_exit(f, 1);
	ASSERT_EXIT_CODE(1, container);
	ASSERT_STATUS(EXITED, container);
	type(CTRL_C);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(3, f->executed);
	TEST_ASSERT_EQUAL_INT(0, f->killed);
}

static void test_attach_until_reader_is_gone(void)
{
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();
	struct worker worker;

	/* As if the user left. The container still runs. */

	close(screen[0]);
	worker_start(&worker, attach_worker, container);

	while (!__atomic_load_n(&worker.finished, __ATOMIC_SEQ_CST)) {
		fake_stream_write(f, 1, "text\n");
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);
	screen[0] = take_fd(); /* So that there is something to close */

	finish_container(container, f);
}

static void test_attach_errors(void)
{
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	ASSERT_FAILS(FAILED, "Invalid keys 'ctrl-1'. They are for example 'ctrl-x,d'",
		     ocre_container_attach(container, keyboard[0], screen[1], errors[1], "ctrl-1", &error) == -1);

	finish_container(container, f);
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running",
		     ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL, &error) == -1);
}

/* The memory of the container must be there until everybody stopped reading */
static void test_remove_while_following(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "text\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "text\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_null_container(void)
{
	TEST_ASSERT_EQUAL_INT(-1, logs(NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(NULL, keyboard[0], screen[1], errors[1], NULL, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_set_foreground(NULL, screen[1], errors[1]));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_set_input(NULL, keyboard[0]));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_logs);
	RUN_TEST(test_logs_of_a_busy_container);
	RUN_TEST(test_logs_of_the_last_start);
	RUN_TEST(test_logs_full);
	RUN_TEST(test_logs_follow_until_exit);
	RUN_TEST(test_follow_until_the_last_restart);
	RUN_TEST(test_remove_while_reader_is_blocked);
	RUN_TEST(test_destroy_while_reader_is_blocked);
	RUN_TEST(test_logs_follow_until_cancelled);
	RUN_TEST(test_logs_follow_is_already_cancelled);
	RUN_TEST(test_logs_until_reader_is_gone);
	RUN_TEST(test_logs_cannot_be_written);
	RUN_TEST(test_logs_without_memory);
	RUN_TEST(test_explicit_output_has_no_logs);
	RUN_TEST(test_output_cannot_be_opened);
	RUN_TEST(test_input_cannot_be_opened);
	RUN_TEST(test_foreground);
	RUN_TEST(test_foreground_is_cancelled);
	RUN_TEST(test_foreground_is_cancelled_during_a_write);
	RUN_TEST(test_full_foreground_is_cancelled);
	RUN_TEST(test_foreground_of_a_running_container);
	RUN_TEST(test_foreground_of_the_next_run);
	RUN_TEST(test_foreground_after_a_failed_start);
	RUN_TEST(test_foreground_is_closed);
	RUN_TEST(test_foreground_is_full);
	RUN_TEST(test_wait_for_space);
	RUN_TEST(test_foreground_is_slow);
	RUN_TEST(test_kill_with_blocked_foreground);
	RUN_TEST(test_set_input);
	RUN_TEST(test_input_of_the_next_run);
	RUN_TEST(test_input_of_detached_containers);
	RUN_TEST(test_set_input_of_others);
	RUN_TEST(test_start_with_files);
	RUN_TEST(test_attach_output);
	RUN_TEST(test_attach_input);
	RUN_TEST(test_attach_ctrl_d);
	RUN_TEST(test_attach_input_of_the_next_run);
	RUN_TEST(test_attach_paste);
	RUN_TEST(test_attach_paste_at_once);
	RUN_TEST(test_attach_two_users);
	RUN_TEST(test_attach_container_does_not_read);
	RUN_TEST(test_attach_not_interactive);
	RUN_TEST(test_attach_leave);
	RUN_TEST(test_attach_user_is_gone);
	RUN_TEST(test_attach_raw);
	RUN_TEST(test_attach_ctrl_c);
	RUN_TEST(test_attach_until_the_last_restart);
	RUN_TEST(test_attach_until_reader_is_gone);
	RUN_TEST(test_attach_errors);
	RUN_TEST(test_remove_while_following);
	RUN_TEST(test_null_container);
	return UNITY_END();
}
