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
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/platform/terminal.h>

#include "../../../src/ocre/container.h"
#include "fake_stream.h"
#include "ocre_fixture.h"

#define CTRL_C "\x03"
#define CTRL_D "\x04"

static int keyboard[2];
static int screen[2];
static int cancel[2];

/* If the keyboard is a shell, or for example a connection */
static atomic_bool is_terminal;

/* To stop who reads the keyboard before it reads */
static atomic_bool hold_reader, reader_is_held;

/* Linux does not need these two */

bool ocre_platform_is_terminal(int fd)
{
	if (fd == keyboard[0]) {
		while (hold_reader) {
			reader_is_held = true;
			usleep(1000);
		}
	}

	return is_terminal;
}

ssize_t ocre_platform_read_available(int fd, void *data, size_t size)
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

/* The container waits until its input ends */
static void expect_end(const struct fake_container *f)
{
	char data[16];

	TEST_ASSERT_EQUAL_INT(0, fcntl(f->fds[0], F_SETFL, 0));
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
	TEST_ASSERT_EQUAL_INT(0, fcntl(fake_last()->fds[0], F_SETFL, O_NONBLOCK));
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
	TEST_ASSERT_EQUAL_INT(0, pipe2(keyboard, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(0, pipe2(screen, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(0, pipe2(cancel, O_NONBLOCK));
	ocre_fixture_set_up();
}

void tearDown(void)
{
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
	TEST_ASSERT_EQUAL_INT(0, fcntl(fake_last()->fds[0], F_SETFL, O_NONBLOCK));
}

/* Only the client that has started the container is its input, and only for this run */
static void test_two_clients(void)
{
	int other[2];
	struct worker worker;
	struct ocre_container *container = create();
	struct client first = {.container = container, .input = keyboard[0]};
	struct client second = {.container = container};

	TEST_ASSERT_EQUAL_INT(0, pipe2(other, O_NONBLOCK));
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

	TEST_ASSERT_EQUAL_INT(0, pipe2(other, O_NONBLOCK));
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

/* Everything arrives as it is, also if this is more than what the container takes at once */
static void test_connection(void)
{
	static char sent[300000];
	static char received[sizeof(sent)];
	size_t written = 0, len = 0;
	struct worker worker;
	struct ocre_container *container = create();

	for (size_t i = 0; i < sizeof(sent); i++) {
		sent[i] = i % 251;
	}

	is_terminal = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_input(container, keyboard[0]));
	start(&worker, container, 1);

	for (int i = 0; i < 60000 && len < sizeof(sent); i++) {
		if (written < sizeof(sent)) {
			const ssize_t n = write(keyboard[1], sent + written, sizeof(sent) - written);

			written += n > 0 ? n : 0;
		}

		const ssize_t n = read(fake_last()->fds[0], received + len, sizeof(received) - len);

		if (n > 0) {
			len += n;
		} else {
			usleep(1000);
		}
	}

	TEST_ASSERT_EQUAL_size_t(sizeof(sent), len);
	TEST_ASSERT_EQUAL_MEMORY(sent, received, sizeof(sent));
	expect_nothing(screen[0]);

	close(keyboard[1]);
	expect_end(fake_last());
	ASSERT_STATUS(RUNNING, container);
	finish(&worker);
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
	RUN_TEST(test_not_possible);
	return UNITY_END();
}
