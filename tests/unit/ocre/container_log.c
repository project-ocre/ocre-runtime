/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The logs of a container and who is attached to it, as in the firmware: the log is in RAM, and there is no terminal of
 * an operating system. The platform for Linux does not have this, so this program builds container.c again.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ocre/platform/stream.h>

#include "ocre_fixture.h"

#define CTRL_C	"\x03"
#define CTRL_X	"\x18"

/* The file descriptors that call functions. Here, only fake_write() calls them. */

#define STREAMS 32

static struct {
	int fd;
	struct ocre_platform_stream functions;
} streams[STREAMS];
static int stream_count;
static bool open_stream_fails;

int ocre_platform_open_stream(const struct ocre_platform_stream *stream)
{
	if (open_stream_fails || stream_count == STREAMS) {
		errno = ENFILE;
		return -1;
	}

	int fd = open("/dev/null", O_RDWR | O_CLOEXEC);

	streams[stream_count].fd = fd;
	streams[stream_count].functions = *stream;
	stream_count++;

	return fd;
}

/* What happens when the container writes to its standard output (1) or error (2) */
static bool fake_write(const struct fake_container *f, int number, const char *text)
{
	/* The same file descriptor can be used again later, so the last one is the correct one */

	for (int i = stream_count - 1; i >= 0; i--) {
		if (streams[i].fd == f->fds[number]) {
			return streams[i].functions.write(streams[i].functions.arg, text, strlen(text));
		}
	}

	TEST_FAIL_MESSAGE("The output of the container is not logged");

	return false;
}

/* The user has a keyboard, and sees two different streams */

static int keyboard[2];
static int screen[2];
static int errors[2];

static void open_pipe(int ends[2])
{
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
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

static void expect_nothing(int fd)
{
	char data[16];

	TEST_ASSERT_EQUAL_INT(-1, read(fd, data, sizeof(data)));
}

void setUp(void)
{
	signal(SIGPIPE, SIG_IGN);
	stream_count = 0;
	open_stream_fails = false;
	open_pipe(keyboard);
	open_pipe(screen);
	open_pipe(errors);
	ocre_fixture_set_up();
}

void tearDown(void)
{
	open_stream_fails = false;
	ocre_fixture_tear_down();
	close_pipe(keyboard);
	close_pipe(screen);
	close_pipe(errors);
}

/* Logs */

static int logs(struct ocre_container *container)
{
	return ocre_container_logs(container, false, -1, screen[1], errors[1]);
}

static int follow_worker(void *container)
{
	return ocre_container_logs(container, true, keyboard[0], screen[1], errors[1]);
}

static void test_logs(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_write(f, 1, "out\n");
	fake_write(f, 2, "err\n");
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	/* Everything again, also after it exits */

	fake_write(f, 1, "more\n");
	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\nmore\n");
	expect(errors[0], "err\n");
}

static void test_logs_of_the_last_start(void)
{
	struct ocre_container *container = create_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	fake_write(f, 1, "first\n");
	finish_container(container, f);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	fake_write(f, 1, "second\n");
	finish_container(container, f);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "second\n");
}

static void test_logs_full(void)
{
	char expected[1024] = "";
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	/* The oldest output is dropped. Only the end of the last lines is sure to be there. */

	for (int i = 0; i < 200; i++) {
		char line[16];

		snprintf(line, sizeof(line), "line %d\n", i);
		fake_write(f, 1, line);
	}

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, logs(container));

	ssize_t len = read(screen[0], expected, sizeof(expected) - 1);
	TEST_ASSERT_GREATER_THAN_INT(0, len);
	TEST_ASSERT_LESS_OR_EQUAL_INT(CONFIG_OCRE_CONTAINER_LOG_SIZE, len);
	TEST_ASSERT_NULL(strstr(expected, "line 0\n"));
	TEST_ASSERT_NOT_NULL(strstr(expected, "line 198\nline 199\n"));
}

static void test_logs_follow_until_exit(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_write(f, 1, "before\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "before\n");
	fake_write(f, 2, "after\n");
	expect(errors[0], "after\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* The log has the output of all the runs, and who reads it does not have to begin again */
static void test_follow_until_the_last_restart(void)
{
	struct worker worker;
	const struct ocre_container_args args = {.restart = "on-failure:2"};
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", NULL, "c", true, false, &args, -1, -1, -1);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	struct fake_container *f = fake_last();

	fake_write(f, 1, "text\n");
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

		fake_write(f, 1, "text\n");
		expect(screen[0], "text\n");
	}

	fake_exit(f, 1);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(3, f->executed);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "text\ntext\ntext\n");

	/* Only the user begins a new log */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);
	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
}

/* Follow a detached container that removes itself. It has ended, but the user has not read everything yet. Returns how
 * much was written before.
 */
static size_t follow_until_blocked(struct worker *worker, struct ocre_context *in, struct ocre_container **container)
{
	char data[1024];
	size_t size = 0;

	*container = ocre_context_create_container(in, "image.wasm", NULL, "c", true, true, NULL, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(*container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(in, *container));

	memset(data, '.', sizeof(data));
	fcntl(screen[1], F_SETFL, O_NONBLOCK);
	while (write(screen[1], data, sizeof(data)) == sizeof(data)) {
		size += sizeof(data);
	}
	fcntl(screen[1], F_SETFL, 0);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(*container));
	fake_write(fake_last(), 1, "text\n");
	worker_start(worker, follow_worker, *container);
	TEST_ASSERT_TRUE(worker_wait_blocked(worker));
	fake_exit(fake_last(), 0);
	usleep(20000);

	return size;
}

static void read_all(struct worker *worker, size_t size)
{
	char data[1024];

	while (size) {
		size -= read(screen[0], data, sizeof(data));
	}

	expect(screen[0], "text\n");
	TEST_ASSERT_EQUAL_INT(0, worker_join(worker));
}

/* The container waits until everybody has read the end of its log, and does not block the others */
static void test_follow_automatic_removal(void)
{
	struct worker worker;
	struct ocre_container *container;
	const size_t size = follow_until_blocked(&worker, context, &container);

	create_container("other");
	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "c"));

	read_all(&worker, size);

	while (ocre_context_get_container_by_id(context, "c")) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(-1, logs(container));
	ocre_container_release(container);
}

static int destroy_worker(void *other)
{
	return ocre_destroy_context(other);
}

/* The container has already begun to remove itself, but now this belongs to who destroys the context */
static void test_destroy_during_automatic_removal(void)
{
	struct worker follow;
	struct worker destroy;
	struct ocre_container *container;
	struct ocre_context *other = ocre_create_context(tmp_path("other"));
	const size_t size = follow_until_blocked(&follow, other, &container);

	worker_start(&destroy, destroy_worker, other);
	TEST_ASSERT_TRUE(worker_wait_blocked(&destroy));
	TEST_ASSERT_EQUAL_INT(0, fake_last()->destroyed);

	read_all(&follow, size);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&destroy));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	ocre_container_release(container);
}

static void test_logs_follow_until_ctrl_c(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_write(f, 1, "text\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "text\n");

	/* It only stops following. The container still runs. */

	type("x" CTRL_C);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static void test_logs_follow_until_user_is_gone(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	/* It is not possible to read from this end */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, true, keyboard[1], screen[1], errors[1]));
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static void test_logs_until_reader_is_gone(void)
{
	int closed[2];
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	open_pipe(closed);
	close(closed[0]);
	fake_write(f, 1, "text\n");

	/* For example, "head" got enough lines. This is not an error, and the container still runs. */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, false, -1, closed[1], errors[1]));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_logs(container, true, keyboard[0], closed[1], errors[1]));
	ASSERT_STATUS(RUNNING, container);

	close(closed[1]);
	finish_container(container, f);
}

static void test_logs_cannot_be_written(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_write(f, 1, "text\n");
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_logs(container, false, -1, -1, -1));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_logs(container, true, -1, -1, -1));

	finish_container(container, f);
}

static void test_logs_without_memory(void)
{
	struct ocre_container *container = create_container("c");
	struct fake_container *f = fake_last();

	/* The container is more important than its log. The first allocation is for the start, and the second for the
	 * log.
	 */

	fail_alloc_start(2);
	int rc = ocre_container_start(container);
	fail_alloc_stop();

	TEST_ASSERT_EQUAL_INT(0, rc);
	fake_write(f, 1, "lost\n");
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect_nothing(screen[0]);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL));

	finish_container(container, f);
}

static void test_explicit_output_has_no_logs(void)
{
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", NULL, "c", true, false,
									 NULL, -1, screen[1], errors[1]);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, stream_count);
	TEST_ASSERT_EQUAL_INT(-1, logs(container));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL));
}

static void test_output_cannot_be_opened(void)
{
	open_stream_fails = true;
	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "image.wasm", NULL, "c", true, false, NULL, -1, -1, -1));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

static void test_input_cannot_be_opened(void)
{
	const struct ocre_container_args args = {.interactive = true};
	int fds[64];
	int count = 0;
	struct rlimit old, limit;

	/* No more file descriptors */

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old));
	limit = old;
	limit.rlim_cur = count_open_fds() + 8;
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));

	while (count < 64 && (fds[count] = dup(STDIN_FILENO)) >= 0) {
		count++;
	}

	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", NULL, "c", true, false,
									 &args, -1, screen[1], errors[1]);

	while (count > 0) {
		close(fds[--count]);
	}

	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old));
	TEST_ASSERT_NULL(container);
}

/* In the foreground */

static void test_foreground(void)
{
	struct worker worker;
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", NULL, "c", false, false, NULL, -1, -1, -1);
	struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], errors[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);

	/* The user sees the output immediately, and it is also in the log */

	TEST_ASSERT_TRUE(fake_write(f, 1, "out\n"));
	TEST_ASSERT_TRUE(fake_write(f, 2, "err\n"));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");
}

static void test_foreground_is_closed(void)
{
	int closed[2];
	struct worker worker;
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", NULL, "c", false, false, NULL, -1, -1, -1);
	struct fake_container *f = fake_last();

	open_pipe(closed);
	close(closed[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, closed[1], closed[1]));

	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);

	/* The container is told */

	TEST_ASSERT_FALSE(fake_write(f, 1, "out\n"));
	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	close(closed[1]);

	TEST_ASSERT_EQUAL_INT(0, logs(container));
	expect(screen[0], "out\n");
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

static void test_set_input(void)
{
	int next[2];
	struct stat own, first;
	struct worker worker;
	const int fds = count_open_fds();
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", NULL, "c", false, false,
									 NULL, -1, screen[1], errors[1]);
	struct fake_container *f = fake_last();

	/* At the beginning, it is the one of this program, but with another number */

	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, f->fds[0]);
	TEST_ASSERT_EQUAL_INT(0, fstat(STDIN_FILENO, &own));
	TEST_ASSERT_EQUAL_INT(0, fstat(f->fds[0], &first));
	TEST_ASSERT_EQUAL_INT(own.st_ino, first.st_ino);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 1);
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
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
	ocre_container_release(container);
}

static void test_set_input_of_others(void)
{
	const struct ocre_container_args args = {.interactive = true};

	/* A detached container, one where the user can attach, and one with a file descriptor of the caller */

	struct ocre_container *containers[] = {
		ocre_context_create_container(context, "image.wasm", NULL, "a", true, false, NULL, -1, -1, -1),
		ocre_context_create_container(context, "image.wasm", NULL, "b", true, false, &args, -1, -1, -1),
		ocre_context_create_container(context, "image.wasm", NULL, "c", false, false, NULL, keyboard[0], -1,
					      -1),
	};

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_NOT_NULL(containers[i]);
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(containers[i], screen[0]));
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(containers[i], -1));
	}

	TEST_ASSERT_EQUAL_INT(keyboard[0], fake_last()->fds[0]);
	type("x");
	expect_input(fake_last(), "x");
}

/* Attach */

static struct ocre_container *start_interactive(void)
{
	const struct ocre_container_args args = {.interactive = true};
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", NULL, "c", true, false, &args, -1, -1, -1);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, fcntl(fake_last()->fds[0], F_SETFL, O_NONBLOCK));

	return container;
}

static int attach_worker(void *container)
{
	return ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL);
}

/* The output from before is not shown. So write until something arrives, to know that it is attached. */
static void start_attach(struct worker *worker, struct ocre_container *container)
{
	char data[256];
	ssize_t len = -1;

	worker_start(worker, attach_worker, container);

	for (int i = 0; i < 5000 && len <= 0; i++) {
		fake_write(fake_last(), 1, ".");
		usleep(1000);
		len = read(screen[0], data, sizeof(data));
	}

	TEST_ASSERT_GREATER_THAN_INT(0, len);

	/* The rest of them */

	fake_write(fake_last(), 1, "\n");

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

	fake_write(f, 1, "before\n");
	start_attach(&worker, container);
	fake_write(f, 1, "out\n");
	fake_write(f, 2, "err\n");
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

	type("again\r");
	expect(f->fds[0], "again\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_attach_container_does_not_read(void)
{
	char data[4096];
	size_t total = 0;
	struct worker worker;
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	/* Fill the input from the other side, so that there is no room for the line */

	memset(data, 'x', sizeof(data));

	for (int fd = 0; fd < 256; fd++) {
		/* Only the end of Ocre does not block and is a socket */

		int type;
		socklen_t len = sizeof(type);

		if (fd == f->fds[0] || getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &len)) {
			continue;
		}

		ssize_t n;
		while ((n = write(fd, data, sizeof(data))) > 0 || (n = write(fd, data, 1)) > 0) {
			total += n;
		}
	}

	TEST_ASSERT_GREATER_THAN_size_t(0, total);

	start_attach(&worker, container);
	type("line\r");
	expect(screen[0], "line\n");

	/* What is typed in the meantime is lost, but the line arrives when the container reads again */

	type("lost");
	usleep(100000);
	expect_nothing(screen[0]);

	while (total) {
		ssize_t n = read(f->fds[0], data, total < sizeof(data) ? total : sizeof(data));
		TEST_ASSERT_GREATER_THAN_INT(0, n);
		total -= n;
	}

	expect(f->fds[0], "line\n");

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

	/* It is not possible to read from this end */

	TEST_ASSERT_EQUAL_INT(1, ocre_container_attach(container, keyboard[1], screen[1], errors[1], NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_attach(container, keyboard[1], screen[1], errors[1], ""));
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static int attach_raw_worker(void *container)
{
	return ocre_container_attach(container, keyboard[0], screen[1], errors[1], "");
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
	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", NULL, "c", true, false, &args, -1, -1, -1);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	struct fake_container *f = fake_last();

	start_attach(&worker, container);

	for (int run = 2; run <= 3; run++) {
		fake_exit(f, 1);
		fake_wait_executing(f, run);
		fake_write(f, 1, "text\n");
		expect(screen[0], "text\n");
	}

	/* While it waits to start again, this also ends it */

	fake_exit(f, 1);
	ASSERT_EXIT_CODE(1, container);
	ASSERT_STATUS(STOPPED, container);
	type(CTRL_C);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container));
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
		fake_write(f, 1, "text\n");
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);
	screen[0] = open("/dev/null", O_RDONLY);

	finish_container(container, f);
}

static void test_attach_errors(void)
{
	struct ocre_container *container = start_interactive();
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(container, keyboard[0], screen[1], errors[1], "ctrl-1"));

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(container, keyboard[0], screen[1], errors[1], NULL));
}

/* The memory of the container must be there until everybody stopped reading */
static void test_remove_while_following(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake_write(f, 1, "text\n");
	worker_start(&worker, follow_worker, container);
	expect(screen[0], "text\n");

	finish_container(container, f);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_null_container(void)
{
	TEST_ASSERT_EQUAL_INT(-1, logs(NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(NULL, keyboard[0], screen[1], errors[1], NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_set_foreground(NULL, screen[1], errors[1]));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_set_input(NULL, keyboard[0]));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_logs);
	RUN_TEST(test_logs_of_the_last_start);
	RUN_TEST(test_logs_full);
	RUN_TEST(test_logs_follow_until_exit);
	RUN_TEST(test_follow_until_the_last_restart);
	RUN_TEST(test_follow_automatic_removal);
	RUN_TEST(test_destroy_during_automatic_removal);
	RUN_TEST(test_logs_follow_until_ctrl_c);
	RUN_TEST(test_logs_follow_until_user_is_gone);
	RUN_TEST(test_logs_until_reader_is_gone);
	RUN_TEST(test_logs_cannot_be_written);
	RUN_TEST(test_logs_without_memory);
	RUN_TEST(test_explicit_output_has_no_logs);
	RUN_TEST(test_output_cannot_be_opened);
	RUN_TEST(test_input_cannot_be_opened);
	RUN_TEST(test_foreground);
	RUN_TEST(test_foreground_is_closed);
	RUN_TEST(test_set_input);
	RUN_TEST(test_set_input_of_others);
	RUN_TEST(test_attach_output);
	RUN_TEST(test_attach_input);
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
