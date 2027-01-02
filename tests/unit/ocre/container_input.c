/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The input of a container that is not detached, as on Zephyr: the container cannot read the shell itself, so who waits
 * for the container reads it. As container_log.c, this program builds container.c again.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <ocre/platform/local.h>
#include <ocre/platform/memory.h>
#include <ocre/platform/terminal.h>

#include "../../../src/ocre/container.h"
#include "fake_stream.h"
#include "make_pipe.h"
#include "ocre_fixture.h"
#include "paste.h"
#include "shared_time.h"

#define CTRL_C "\x03"
#define CTRL_D "\x04"

static int keyboard[2];
static int screen[2];
static int cancel[2];

/* If the keyboard is a shell, or for example a connection */
static atomic_bool is_terminal;

/* To stop who reads the keyboard before it reads */
static atomic_bool hold_reader, reader_is_held;

/* If the container has asked for its input, and if somebody has looked at it */
static atomic_bool is_wanted;
static atomic_int checks;

/* The connection of the terminal was lost, and if somebody has noticed it */
static atomic_bool is_gone, gone_is_read;

/* How often somebody has waited for a change of the container */
static atomic_int waits;

/* If this is true, the time is now_ms, and only changes when the test says it */
static atomic_bool is_frozen;
static int64_t now_ms; /* Only with the functions of shared_time.h */

/* How often something was written to the screen */
static atomic_int echo_writes;

/* How many bytes the container got: all that is neither for the keyboard nor for the screen */
static atomic_int given;

/* How often nobody looked at the keyboard for some time, although there were keys */
static atomic_int long_waits;

ssize_t __real_write(int fd, const void *data, size_t size);

ssize_t __wrap_write(int fd, const void *data, size_t size)
{
	echo_writes += fd == screen[1];

	const ssize_t len = __real_write(fd, data, size);

	keys_moved(fd, 1, len);
	given += fd != keyboard[1] && fd != screen[1] && len > 0 ? len : 0;

	return len;
}

ssize_t __real_read(int fd, void *data, size_t size);

ssize_t __wrap_read(int fd, void *data, size_t size)
{
	if (is_gone && fd == keyboard[0]) {
		gone_is_read = true;
		errno = ECONNRESET;
		return -1;
	}

	const ssize_t len = __real_read(fd, data, size);

	keys_moved(fd, 0, len);

	return len;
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

int __real_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline);

int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline)
{
	struct timespec now;

	__wrap_clock_gettime(CLOCK_MONOTONIC, &now);

	const long long left_ms =
		(deadline->tv_sec - now.tv_sec) * 1000LL + (deadline->tv_nsec - now.tv_nsec) / 1000000;

	long_waits += left_ms > 20 && count_unread(keyboard) > 0;
	waits++;

	if (!is_frozen) {
		return __real_pthread_cond_timedwait(cond, mutex, deadline);
	}

	/* The time of the deadline never comes. Look again soon. */

	struct timespec soon;

	__real_clock_gettime(CLOCK_MONOTONIC, &soon);
	soon.tv_nsec += 1000000;
	soon.tv_sec += soon.tv_nsec / 1000000000;
	soon.tv_nsec %= 1000000000;

	return __real_pthread_cond_timedwait(cond, mutex, &soon);
}

/* Linux does not need these. On Zephyr, a terminal is a stream, and two of the others are inline functions. */

bool __wrap_ocre_platform_is_stream(int fd);
bool __wrap_ocre_platform_is_terminal(int fd);
bool __wrap_ocre_platform_local_is_wanted(int end);
ssize_t __wrap_ocre_platform_read_available(int fd, void *data, size_t size);

bool __wrap_ocre_platform_is_stream(int fd)
{
	if (fd == keyboard[0]) {
		while (hold_reader) {
			reader_is_held = true;
			usleep(1000);
		}
	}

	return is_terminal;
}

bool __wrap_ocre_platform_is_terminal(int fd)
{
	return __wrap_ocre_platform_is_stream(fd);
}

bool __wrap_ocre_platform_local_is_wanted(int end)
{
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, end);
	checks++;

	return is_wanted;
}

ssize_t __wrap_ocre_platform_read_available(int fd, void *data, size_t size)
{
	return read(fd, data, size);
}

static void type(const char *keys)
{
	TEST_ASSERT_EQUAL_INT(strlen(keys), write(keyboard[1], keys, strlen(keys)));
}

/* Wait until exactly this arrives */
static void expect(int fd, const char *text)
{
	char data[64];
	size_t len = 0;

	for (int i = 0; i < 5000 && len < strlen(text); i++) {
		const ssize_t n = read(fd, data + len, sizeof(data) - 1 - len);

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
	TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
}

/* If the read of the container waits */
static void set_input_flags(const struct fake_container *f, int flags)
{
#ifdef __ZEPHYR__
	/* The standard input is for a container without any input. It is always at its end, and has no flags. */

	if (!f->fds[0]) {
		return;
	}
#endif
	TEST_ASSERT_EQUAL_INT(0, fcntl(f->fds[0], F_SETFL, flags));
}

/* The container waits until its input ends */
static void expect_end(const struct fake_container *f)
{
	char data[16];

	set_input_flags(f, 0);
	TEST_ASSERT_EQUAL_INT(0, read(f->fds[0], data, sizeof(data)));
}

static int start_and_wait_worker(void *container)
{
	return ocre_container_start_and_wait(container, NULL, cancel[0], NULL);
}

static struct ocre_container *create(void)
{
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);

	return container;
}

/* Start it for the nth time */
static void start(struct worker *worker, struct ocre_container *container, int n)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, screen[1], screen[1]));
	worker_start(worker, start_and_wait_worker, container);
	fake_wait_executing(fake_last(), n);
	set_input_flags(fake_last(), O_NONBLOCK);
}

static void finish(struct worker *worker)
{
	fake_exit(fake_last(), 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(worker));
}

void setUp(void)
{
	fake_stream_reset();
	is_terminal = true;
	hold_reader = reader_is_held = false;
	is_wanted = true;
	is_gone = gone_is_read = is_frozen = false;
	checks = echo_writes = long_waits = waits = 0;
	make_pipe_with_space(keyboard, KEYBOARD_SIZE);
	count_keys(0, keyboard);
	make_pipe_with_space(screen, KEYBOARD_SIZE);
	make_short_pipe(cancel);
	never_wait(keyboard);
	never_wait(screen);
	never_wait(cancel);
	ocre_fixture_set_up();
}

void tearDown(void)
{
	/* After a test that failed, somebody could still wait for these */

	hold_reader = is_frozen = false;
	fake_runtime_let_end();
	ocre_deinitialize();

	for (int i = 0; i < 2; i++) {
		close(keyboard[i]);
		close(screen[i]);
		close(cancel[i]);
	}

	ocre_fixture_tear_down();
}

/* Complete lines, which the user can see and correct. Each run has its own input. */
static void test_shell(void)
{
	struct worker worker;
	struct ocre_container *container = create();

	for (int run = 1; run <= 2; run++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
		start(&worker, container, run);

		type("helo\blo");
		expect(screen[0], "helo\b \blo");
		expect_nothing(fake_last()->fds[0]);
		type("\r");
		expect(fake_last()->fds[0], "hello\n");
		expect(screen[0], "\n");

		/* Who called this looks for Ctrl-C itself */

		type("a" CTRL_C "b\r");
		expect(fake_last()->fds[0], "ab\n");
		expect(screen[0], "ab\n");

		type("end\r" CTRL_D);
		expect(fake_last()->fds[0], "end\n");
		expect_end(fake_last());
		ASSERT_STATUS(RUNNING, container);
		finish(&worker);
		expect(screen[0], "end\n");
	}
}

/* The clients of a server give their input when they start the container */
struct client {
	struct ocre_container *container;
	int input;
	struct ocre_error error;
};

static int run_client(void *arg)
{
	struct client *client = arg;
	const int foreground[] = {screen[1], screen[1]};
	const struct ocre_container_files files = {.foreground = foreground, .input = &client->input};

	return ocre_container_start_with_files(client->container, &files, NULL, -1, &client->error);
}

static void start_client(struct worker *worker, struct client *client, int n)
{
	worker_start(worker, run_client, client);
	fake_wait_executing(fake_last(), n);
	set_input_flags(fake_last(), O_NONBLOCK);
}

/* Only the client that has started the container is its input, and only for this run */
static void test_two_clients(void)
{
	int other[2];
	struct worker worker;
	struct ocre_container *container = create();
	struct client first = {.container = container, .input = keyboard[0]};
	struct client second = {.container = container};

	make_short_pipe(other);
	never_wait(other);
	second.input = other[0];
	start_client(&worker, &first, 1);
	TEST_ASSERT_NOT_EQUAL_INT(0, run_client(&second));
	TEST_ASSERT_EQUAL_STRING("Container 'c' is already running", second.error.text);
	ocre_error_clear(&second.error);
	TEST_ASSERT_EQUAL_INT(6, write(other[1], "other\r", 6));
	type("first\r");
	expect(fake_last()->fds[0], "first\n");
	expect_nothing(fake_last()->fds[0]);
	finish(&worker);

	/* Now it has none, also if nobody says so */

	start(&worker, container, 2);
	expect_end(fake_last());
	finish(&worker);
	close(other[0]);
	close(other[1]);
}

/* Who has waited for a run can still read a line when the next run is already there, which is of somebody else */
static void test_line_after_the_end(void)
{
	int other[2];
	struct worker old, new;
	struct ocre_container *container = create();
	struct client first = {.container = container, .input = keyboard[0]};
	struct client second = {.container = container};

	make_short_pipe(other);
	never_wait(other);
	second.input = other[0];
	hold_reader = true;
	start_client(&old, &first, 1);

	while (!reader_is_held) {
		usleep(1000);
	}

	type("old\r");
	fake_exit(fake_last(), 0);

	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_EXITED) {
		usleep(1000);
	}

	start_client(&new, &second, 2);
	hold_reader = false;

	/* The first one gives back its input now, and must not take away the one of the second one */

	TEST_ASSERT_EQUAL_INT(0, worker_join(&old));
	TEST_ASSERT_EQUAL_INT(4, write(other[1], "new\r", 4));
	expect(fake_last()->fds[0], "new\n");
	finish(&new);
	close(other[0]);
	close(other[1]);
}

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define CONNECTION_SIZE 20000
#else
#define CONNECTION_SIZE 300000
#endif

/* Everything arrives as it is, also if this is more than what the container takes at once */
static void test_connection(void)
{
	char *sent = malloc(CONNECTION_SIZE);
	char *received = malloc(CONNECTION_SIZE);
	size_t written = 0, len = 0;
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_TRUE(sent && received);

	for (size_t i = 0; i < CONNECTION_SIZE; i++) {
		sent[i] = i % 251;
	}

	is_terminal = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);

	for (int i = 0; i < 60000 && len < CONNECTION_SIZE; i++) {
		if (written < CONNECTION_SIZE) {
			const ssize_t n = write(keyboard[1], sent + written, CONNECTION_SIZE - written);

			written += n > 0 ? n : 0;
		}

		const ssize_t n = read(fake_last()->fds[0], received + len, CONNECTION_SIZE - len);

		if (n > 0) {
			len += n;
		} else {
			usleep(1000);
		}
	}

	TEST_ASSERT_EQUAL_size_t(CONNECTION_SIZE, len);
	TEST_ASSERT_EQUAL_MEMORY(sent, received, CONNECTION_SIZE);
	expect_nothing(screen[0]);

	close(keyboard[1]);
	expect_end(fake_last());
	ASSERT_STATUS(RUNNING, container);
	finish(&worker);
	free(sent);
	free(received);
}

/* The files belong to the caller, who does not wait anymore. The container goes on without input. */
static void test_cancelled(void)
{
	char key;
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);
	TEST_ASSERT_EQUAL_INT(1, write(cancel[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);
	expect_end(fake_last());

	/* The next keys are for the shell */

	type("k");
	usleep(100000);
	TEST_ASSERT_EQUAL_INT(1, read(keyboard[0], &key, 1));
	fake_exit(fake_last(), 0);
	ASSERT_EXIT_CODE(0, container);
}

/* Wait until somebody has looked several times if the container wants its input, so that this time is over */
static void wait_for_checks(void)
{
	const int before = checks;

	for (int i = 0; i < 5000 && checks < before + 3; i++) {
		usleep(1000);
	}

	TEST_ASSERT_GREATER_OR_EQUAL_INT(before + 3, checks);
}

/* The time for this begins when the program runs, and not before. Until the container asks, the keys stay in the shell.
 */
static void test_slow_start(void)
{
	struct worker worker;
	struct ocre_container *container = create();

	shared_time_set(&now_ms, 1000000);
	is_frozen = true;
	is_wanted = false;
	fake.never_ready = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);
	type("one\r");
	shared_time_add(&now_ms, 60000);
	usleep(20000);
	TEST_ASSERT_EQUAL_INT(4, count_unread(keyboard));
	TEST_ASSERT_EQUAL_INT(0, checks);

	fake_set_ready();
	wait_for_checks();
	shared_time_add(&now_ms, 999);
	wait_for_checks();
	TEST_ASSERT_EQUAL_INT(4, count_unread(keyboard));
	expect_nothing(screen[0]);

	/* After one second, they are for the container in any case, because somebody has to look for Ctrl-C */

	shared_time_add(&now_ms, 1);
	expect(fake_last()->fds[0], "one\n");
	expect(screen[0], "one\n");
	finish(&worker);
}

/* If the container asks for its input, nobody has to wait until the second is over */
static void test_wanted_keys(void)
{
	struct worker worker;
	struct ocre_container *container = create();

	shared_time_set(&now_ms, 1000000);
	is_frozen = true;
	is_wanted = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	type("one\r");
	start(&worker, container, 1);
	wait_for_checks();
	expect_nothing(fake_last()->fds[0]);
	is_wanted = true;
	expect(fake_last()->fds[0], "one\n");
	finish(&worker);
}

/* What the user types while a container runs that does not read is for the next command, if it ends soon */
static void test_unwanted_keys(void)
{
	char keys[8];
	struct worker worker;
	struct ocre_container *container = create();

	is_wanted = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	type("next\r");
	start(&worker, container, 1);

	wait_for_checks();
	finish(&worker);
	expect_nothing(screen[0]);
	TEST_ASSERT_EQUAL_INT(5, read(keyboard[0], keys, sizeof(keys)));
	TEST_ASSERT_EQUAL_MEMORY("next\r", keys, 5);

	/* The container gets them as soon as it reads */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	type("one\r");
	start(&worker, container, 2);
	is_wanted = true;
	expect(fake_last()->fds[0], "one\n");

	/* After some time, they are for the container in any case, because somebody has to look for Ctrl-C */

	finish(&worker);
	is_wanted = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	type("two\r");
	start(&worker, container, 3);
	expect(fake_last()->fds[0], "two\n");
	finish(&worker);
}

/* The user pastes more than what fits before the container: lines of 50 characters. Returns what the container gets. */
static char *paste_lines(void)
{
	char *lines = ocre_platform_malloc(PASTE_SIZE);

	TEST_ASSERT_NOT_NULL(lines);
	set_input_size(fake_last()->fds[0]);

	for (size_t i = 0; i < PASTE_SIZE; i++) {
		lines[i] = (char)('a' + i / 50 % 26);
	}

	for (size_t i = 49; i < PASTE_SIZE; i += 50) {
		lines[i] = '\r';
	}

	TEST_ASSERT_EQUAL_INT(PASTE_SIZE, write(keyboard[1], lines, PASTE_SIZE));

	for (size_t i = 49; i < PASTE_SIZE; i += 50) {
		lines[i] = '\n';
	}

	return lines;
}

/* As long as there are keys, the next ones are read at once, and the user gets their echo in large parts. But each line
 * has its echo before the container can answer to it.
 */
static void test_paste_at_once(void)
{
	char *lines = ocre_platform_malloc(AT_ONCE_SIZE);
	char *received = ocre_platform_malloc(AT_ONCE_SIZE);
	char *echo = ocre_platform_malloc(AT_ONCE_SIZE);
	size_t len = 0, echo_len = 0;
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_TRUE(lines && received && echo);

	for (size_t i = 0; i < AT_ONCE_SIZE; i++) {
		lines[i] = i % 60 == 59 ? '\r' : (char)('a' + i / 60 % 26);
	}

	/* It looks at the keyboard for the first time when they are all there */

	is_wanted = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);
	TEST_ASSERT_EQUAL_INT(AT_ONCE_SIZE, write(keyboard[1], lines, AT_ONCE_SIZE));
	wait_for_checks();
	long_waits = 0;
	is_wanted = true;

	for (int i = 0; i < 5000 && (len < AT_ONCE_SIZE || echo_len < AT_ONCE_SIZE); i++) {
		ssize_t n = read(fake_last()->fds[0], received + len, AT_ONCE_SIZE - len);

		len += n > 0 ? n : 0;
		n = read(screen[0], echo + echo_len, AT_ONCE_SIZE - echo_len);
		echo_len += n > 0 ? n : 0;
		TEST_ASSERT_GREATER_OR_EQUAL_size_t(len, echo_len);
		usleep(1000);
	}

	printf("%d writes for the echo of %d characters\n", echo_writes, AT_ONCE_SIZE);
	finish(&worker);

	for (size_t i = 59; i < AT_ONCE_SIZE; i += 60) {
		lines[i] = '\n';
	}

	TEST_ASSERT_EQUAL_size_t(AT_ONCE_SIZE, len);
	TEST_ASSERT_EQUAL_MEMORY(lines, received, AT_ONCE_SIZE);
	TEST_ASSERT_EQUAL_size_t(AT_ONCE_SIZE, echo_len);
	TEST_ASSERT_EQUAL_MEMORY(lines, echo, AT_ONCE_SIZE);

	/* One for each line, and one at the end of each round. The first wait can begin before is_wanted changes. */

	TEST_ASSERT_LESS_OR_EQUAL_INT(AT_ONCE_LINES + 12, echo_writes);
	TEST_ASSERT_LESS_OR_EQUAL_INT(1, long_waits);
	ocre_platform_free(lines);
	ocre_platform_free(received);
	ocre_platform_free(echo);
}

/* Nothing is lost if the container is only slow */
static void test_paste(void)
{
	char *received = ocre_platform_malloc(PASTE_SIZE);
	char echo[1000];
	size_t len = 0;
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_NOT_NULL(received);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);

	given = 0;

	char *lines = paste_lines();

	/* There is no space for one more line, and the container still does something else */

	for (int i = 0; i < 10000 && given <= INPUT_SIZE - 50; i++) {
		usleep(1000);
	}

	usleep(200000);

	for (int i = 0; i < 30000 && len < PASTE_SIZE; i++) {
		const ssize_t n =
			read(fake_last()->fds[0], received + len, len + 700 < PASTE_SIZE ? 700 : PASTE_SIZE - len);

		len += n > 0 ? n : 0;
		usleep(1000);

		while (read(screen[0], echo, sizeof(echo)) > 0) {
		}
	}

	TEST_ASSERT_EQUAL_size_t(PASTE_SIZE, len);
	TEST_ASSERT_EQUAL_MEMORY(lines, received, PASTE_SIZE);
	finish(&worker);
	ocre_platform_free(lines);
	ocre_platform_free(received);
}

/* If it does not read at all, the rest is lost, because Ctrl-C can come after it */
static void test_paste_without_reader(void)
{
	char *received = ocre_platform_malloc(PASTE_SIZE);
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_NOT_NULL(received);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);

	char *lines = paste_lines();

	type(CTRL_D);

	for (int i = 0; i < 10000 && count_unread(keyboard); i++) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(0, count_unread(keyboard));
	ASSERT_STATUS(RUNNING, container);

	/* It gets complete lines, and then the end, which is not lost */

	size_t len = 0;
	ssize_t n;

	set_input_flags(fake_last(), 0);

	while ((n = read(fake_last()->fds[0], received + len, PASTE_SIZE - len)) > 0) {
		len += n;
	}

	TEST_ASSERT_EQUAL_INT(0, n);
	TEST_ASSERT_GREATER_OR_EQUAL_size_t(INPUT_SIZE - 96, len);
	TEST_ASSERT_LESS_THAN_size_t(PASTE_SIZE, len);
	TEST_ASSERT_EQUAL_size_t(0, len % 50);
	TEST_ASSERT_EQUAL_MEMORY(lines, received, len);
	finish(&worker);
	ocre_platform_free(lines);
	ocre_platform_free(received);
}

/* The caller kills the container if the terminal is gone. It must not find the end of its input before that. */
static void test_lost_terminal(void)
{
	struct worker worker;
	struct ocre_container *container = create();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);
	type("one\r");
	expect(fake_last()->fds[0], "one\n");
	is_gone = true;

	for (int i = 0; i < 5000 && !gone_is_read; i++) {
		usleep(1000);
	}

	TEST_ASSERT_TRUE(gone_is_read);

	/* When it waits again, it has done everything that it does because of this. The first time can be the one
	 * before. */

	const int before = waits;

	for (int i = 0; i < 5000 && waits < before + 2; i++) {
		usleep(1000);
	}

	TEST_ASSERT_GREATER_OR_EQUAL_INT(before + 2, waits);
	expect_nothing(fake_last()->fds[0]);
	TEST_ASSERT_EQUAL_INT(1, write(cancel[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	expect_end(fake_last());
	fake_exit(fake_last(), 0);
	ASSERT_EXIT_CODE(0, container);
}

static void test_not_possible(void)
{
	struct ocre_container *container = create_container("detached");

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(NULL, keyboard[0]));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	container = create();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	ocre_container_release(container);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_shell);
	RUN_TEST(test_two_clients);
	RUN_TEST(test_line_after_the_end);
	RUN_TEST(test_connection);
	RUN_TEST(test_cancelled);
	RUN_TEST(test_unwanted_keys);
	RUN_TEST(test_slow_start);
	RUN_TEST(test_wanted_keys);
	RUN_TEST(test_paste_at_once);
	RUN_TEST(test_paste);
	RUN_TEST(test_paste_without_reader);
	RUN_TEST(test_lost_terminal);
	RUN_TEST(test_not_possible);
	return UNITY_END();
}
