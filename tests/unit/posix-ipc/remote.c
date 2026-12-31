/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/remote.h>
#include <ocre/ipc/tcp.h>

#include "../common/fail_alloc.h"
#include "../common/worker.h"

/* The daemon is a thread that follows a script: first it waits for a text, then it sends the other one. Then it goes on
 * with the next step, on the same connection or on a new one, or closes the connection.
 */
struct step {
	const char *expected;
	const char *answer;
	bool reconnect;
};

static struct ocre_ipc_address address;
static int listener;
static const struct step *steps;
static struct worker daemon_thread;
static char received[65536];

static struct ocre_ipc_remote *idle;
static int connections;

static struct ocre_ipc_message request;
static struct ocre_ipc_message answer;
static struct ocre_error error;

/* The files of the user, and the other ends */
static int input[2];
static int output[2];

static int run_daemon(void *arg)
{
	size_t len = 0;
	int s = accept4((int)(intptr_t)arg, NULL, NULL, SOCK_CLOEXEC);

	connections = 1;
	memset(received, 0, sizeof(received));

	for (const struct step *step = steps; s >= 0 && step->expected; step++) {
		while (!strstr(received, step->expected)) {
			const ssize_t n = recv(s, received + len, sizeof(received) - 1 - len, 0);

			if (n <= 0) {
				/* The client is gone */

				close(s);
				return 1;
			}

			len += n;
		}

		send(s, step->answer, strlen(step->answer), MSG_NOSIGNAL);

		if (step->reconnect) {
			close(s);
			s = accept4((int)(intptr_t)arg, NULL, NULL, SOCK_CLOEXEC);
			connections++;
			len = 0;
			memset(received, 0, sizeof(received));
		}
	}

	close(s);

	return 0;
}

static void start_daemon(const struct step *script)
{
	steps = script;

	/* The thread waits in accept() */

	fcntl(listener, F_SETFL, 0);
	worker_start(&daemon_thread, run_daemon, (void *)(intptr_t)listener);
}

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_address_parse("tcp://127.0.0.1:0", &address, NULL));
	listener = ocre_ipc_tcp_listen(&address, &error);
	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, listener, error.text);
	TEST_ASSERT_NOT_EQUAL_INT(0, atoi(address.port));
	TEST_ASSERT_EQUAL_INT(0, pipe2(input, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(output, O_CLOEXEC));
	request = (struct ocre_ipc_message){.request = OCRE_IPC_START};
	ocre_ipc_add(&request, "id", "web\n");
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_ipc_remote_close(idle, true);
	idle = NULL;
	ocre_ipc_clear(&request);
	ocre_ipc_clear(&answer);
	ocre_error_clear(&error);
	close(listener);

	for (int i = 0; i < 2; i++) {
		close(input[i]);
		close(output[i]);
	}
}

static int call(bool with_files, struct ocre_ipc_wait *wait)
{
	const int files[OCRE_IPC_STDIO_COUNT] = {input[0], output[1], output[1]};

	return ocre_ipc_remote_call(&address, NULL, &idle, &request, with_files ? files : NULL, wait, &answer, &error);
}

static void check_lost(const char *reason)
{
	char expected[200];

	snprintf(expected, sizeof(expected), "Lost the connection to 'tcp://127.0.0.1:%s': %s", address.port, reason);
	TEST_ASSERT_EQUAL_INT(-1, call(true, NULL));
	TEST_ASSERT_EQUAL_STRING(expected, error.text);
	ocre_error_clear(&error);
	worker_join(&daemon_thread);
}

static void test_without_files(void)
{
	static const struct step script[] = {{"\n\n", "ocre 1 ok\nid=a\n"}, {"\n\n", "\n"}, {0}};

	request.request = OCRE_IPC_CONTAINERS;
	start_daemon(script);
	TEST_ASSERT_EQUAL_INT(0, call(false, NULL));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_STRING("ocre 1 containers\nid=web\\n\n\n", received);
	TEST_ASSERT_EQUAL_STRING("a", ocre_ipc_get(&answer, "id"));
}

static void test_with_files(void)
{
	static const struct step script[] = {
		{"streams=inside\n\n", "ocre 1 ok\n\nmore 0 100\n"},
		{"data 0 5\nhelloend 0\n", "data 1 4\nout\ndata 2 4\nerr\n"},
		{"more 2 16384\n", "ocre 1 ok\nexit_code=3\n\n"},
		{0},
	};
	char text[20] = {0};

	TEST_ASSERT_EQUAL_INT(5, write(input[1], "hello", 5));
	close(input[1]);
	input[1] = -1;
	start_daemon(script);
	TEST_ASSERT_EQUAL_INT(0, call(true, NULL));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(0, strncmp(received, "ocre 1 start\nid=web\\n\nstreams=inside\n\n", 38));
	TEST_ASSERT_EQUAL_STRING("3", ocre_ipc_get(&answer, "exit_code"));
	TEST_ASSERT_EQUAL_INT(8, read(output[0], text, sizeof(text)));
	TEST_ASSERT_EQUAL_STRING("out\nerr\n", text);
}

/* Nothing was sent, so the user has not lost any input */
static void test_refused(void)
{
	static const struct step busy[] = {{"\n\n", "ocre 1 error busy\nmessage=No\n\n"}, {0}};
	static const struct step old[] = {{"\n\n", "ocre 1 error unknown_field\nmessage=No\n\n"}, {0}};
	char expected[200];
	int available = 0;

	TEST_ASSERT_EQUAL_INT(5, write(input[1], "hello", 5));
	start_daemon(busy);
	TEST_ASSERT_EQUAL_INT(0, call(true, NULL));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_BUSY, answer.error);
	TEST_ASSERT_EQUAL_STRING("No", ocre_ipc_get(&answer, "message"));
	ocre_ipc_clear(&answer);
	worker_join(&daemon_thread);

	start_daemon(old);
	TEST_ASSERT_EQUAL_INT(-1, call(true, NULL));
	worker_join(&daemon_thread);
	snprintf(expected, sizeof(expected),
		 "The daemon at 'tcp://127.0.0.1:%s' cannot do this over the network, or it is too old", address.port);
	TEST_ASSERT_EQUAL_STRING(expected, error.text);

	struct pollfd pfd = {.fd = input[0], .events = POLLIN};

	available = poll(&pfd, 1, 0);
	TEST_ASSERT_EQUAL_INT(1, available);
}

static void test_direct_files(void)
{
	ocre_ipc_add(&request, "direct_stdout", "1");
	TEST_ASSERT_EQUAL_INT(-1, call(true, NULL));
	TEST_ASSERT_EQUAL_STRING("A container cannot use the files of a remote client itself", error.text);
}

static void set_id(const char *id)
{
	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);
	request.request = OCRE_IPC_START;
	ocre_ipc_add(&request, "id", id);
}

/* Several requests on one connection, with and without files */
static void test_many_requests(void)
{
	static const struct step script[] = {
		{"id=a\nstreams=inside\n\n", "ocre 1 ok\n\nmore 0 3\n"},
		{"data 0 3\nhel", "data 1 3\noneocre 1 ok\nexit_code=1\n\n"},
		{"id=b\n\n", "ocre 1 error not_running\n\n"},
		{"id=c\nstreams=inside\n\n", "ocre 1 ok\n\nmore 0 2\n"},
		{"data 0 2\nlo", "data 1 3\ntwoocre 1 ok\nexit_code=3\n\n"},
		{0},
	};
	char text[20] = {0};

	/* What the first one does not take is for the next one */

	TEST_ASSERT_EQUAL_INT(5, write(input[1], "hello", 5));
	start_daemon(script);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(true, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("1", ocre_ipc_get(&answer, "exit_code"));

	struct ocre_ipc_remote *const first = idle;

	TEST_ASSERT_NOT_NULL(first);
	set_id("b");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_NOT_RUNNING, answer.error);
	set_id("c");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(true, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("3", ocre_ipc_get(&answer, "exit_code"));
	TEST_ASSERT_EQUAL_PTR(first, idle);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(1, connections);
	TEST_ASSERT_EQUAL_INT(6, read(output[0], text, sizeof(text)));
	TEST_ASSERT_EQUAL_STRING("onetwo", text);
}

/* The daemon has closed the connection between two requests, before or after we have sent the next one */
static void test_closed_between_requests(void)
{
	static const struct step before[] = {{"id=a\n", "ocre 1 ok\n\nocre 1 error closing\n\n", true},
					     {"id=b\n", "ocre 1 ok\nexit_code=2\n\n"},
					     {0}};
	static const struct step after[] = {{"id=a\n", "ocre 1 ok\n\n"},
					    {"id=b\n", "ocre 1 error closing\n\n", true},
					    {"id=b\nstreams=inside\n\n", "ocre 1 ok\n\n"},
					    {"more 2", "ocre 1 ok\nexit_code=2\n\n"},
					    {0}};
	static const struct step new[] = {
		{"id=a\n", "ocre 1 error closing\n\n", true}, {"id=a\n", "ocre 1 ok\n\n"}, {0}};

	start_daemon(before);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	set_id("b");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("2", ocre_ipc_get(&answer, "exit_code"));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(2, connections);
	ocre_ipc_remote_close(idle, true);
	idle = NULL;

	start_daemon(after);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	set_id("b");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(true, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("2", ocre_ipc_get(&answer, "exit_code"));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(2, connections);
	TEST_ASSERT_NOT_NULL(idle);
	ocre_ipc_remote_close(idle, true);
	idle = NULL;

	/* A new connection can also be closed like this, if the daemon has no more files */

	start_daemon(new);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(2, connections);
}

/* The daemon could have done what we want, a part of the input can be lost, or it could always say that it is closing.
 * So there is no other try.
 */
static void test_lost_after_a_request(void)
{
	static const struct step script[] = {{"id=a\n", "ocre 1 ok\n\n"}, {"id=b\n", "ocre"}, {0}};
	static const struct step accepted[] = {{"id=c\nstreams=inside\n\n", "ocre 1 ok\n\nmore 0 16384\n"},
					       {"more 2", "end 0\nend 1\nend 2\nocre 1 error closing\n\n"},
					       {0}};
	static const struct step ending[] = {
		{"id=d\n", "ocre 1 error closing\n\n", true}, {"id=d\n", "ocre 1 error closing\n\n", true},
		{"id=d\n", "ocre 1 error closing\n\n", true}, {"id=d\n", "ocre 1 error closing\n\n", true},
		{"id=d\n", "ocre 1 error closing\n\n"},	      {0}};

	start_daemon(script);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	set_id("b");
	check_lost("It was closed before the answer");
	TEST_ASSERT_EQUAL_INT(1, connections);
	TEST_ASSERT_NULL(idle);

	start_daemon(accepted);
	set_id("c");
	check_lost("It was closed before the answer");
	TEST_ASSERT_EQUAL_INT(1, connections);
	TEST_ASSERT_NULL(idle);

	start_daemon(ending);
	set_id("d");
	check_lost("It was closed before the answer");
	TEST_ASSERT_EQUAL_INT(OCRE_IPC_MAX_TRIES, connections);
	TEST_ASSERT_NULL(idle);
}

/* The daemon closes the connection after this one, so it is not used again */
static void test_last_answer(void)
{
	static const struct step script[] = {{"\n\n", "ocre 1 error busy\n\n"}, {0}};

	start_daemon(script);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_BUSY, answer.error);
	TEST_ASSERT_NULL(idle);
	worker_join(&daemon_thread);
}

/* A request that cannot be sent does not use the connection */
static void test_direct_files_between(void)
{
	static const struct step script[] = {{"id=a\n", "ocre 1 ok\n\n"}, {"id=b\n", "ocre 1 ok\n\n"}, {0}};

	start_daemon(script);
	set_id("a");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	set_id("x");
	ocre_ipc_add(&request, "direct_stdin", "1");
	TEST_ASSERT_EQUAL_INT(-1, call(true, NULL));
	ocre_error_clear(&error);
	set_id("b");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(false, NULL), error.text);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
	TEST_ASSERT_EQUAL_INT(1, connections);
}

/* An answer that is not complete is not an answer */
static void test_lost(void)
{
	static const struct step at_once[] = {{0}};
	static const struct step after_ok[] = {{"\n\n", "ocre 1 ok\n\n"}, {0}};
	static const struct step in_answer[] = {{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "ocre 1 ok\nexit_code=0\n"}, {0}};
	static const struct step in_block[] = {{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "data 1 100\nhello"}, {0}};
	static const struct step invalid[] = {{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "data 1 99999\n"}, {0}};
	static const char closed[] = "It was closed before the answer";

	start_daemon(at_once);
	check_lost(closed);
	start_daemon(after_ok);
	check_lost(closed);
	start_daemon(in_answer);
	check_lost(closed);
	start_daemon(in_block);
	check_lost(closed);
	start_daemon(invalid);
	check_lost("The daemon has sent something that is not valid");
}

static void test_invalid_answer(void)
{
	static const struct step script[] = {{"\n\n", "HTTP/1.1 400\n\n"}, {0}};

	start_daemon(script);
	TEST_ASSERT_EQUAL_INT(-1, call(true, NULL));
	worker_join(&daemon_thread);
	TEST_ASSERT_EQUAL_STRING("Invalid answer: This is not a message of Ocre", error.text);
}

static int call_and_wait(void *arg)
{
	return call(true, arg);
}

static void test_cancelled(void)
{
	static const struct step script[] = {{"\n\n", "ocre 1 ok\n\n"}, {"never", ""}, {0}};
	struct worker worker;
	int cancel[2];

	TEST_ASSERT_EQUAL_INT(0, pipe2(cancel, O_CLOEXEC));

	struct ocre_ipc_wait wait = {.cancel_fd = cancel[0]};

	start_daemon(script);
	worker_start(&worker, call_and_wait, &wait);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	close(cancel[1]);
	TEST_ASSERT_EQUAL_INT(-1, worker_join(&worker));
	TEST_ASSERT_TRUE(wait.cancelled);
	TEST_ASSERT_NULL(error.text);

	/* The daemon has seen it */

	TEST_ASSERT_EQUAL_INT(1, worker_join(&daemon_thread));
	close(cancel[0]);
}

/* As in "ocre logs web | head -n 1", where nobody reads at all */
static void test_output_closed_before(void)
{
	static const struct step script[] = {{"\n\n", "ocre 1 ok\n\n"}, {"end 1\nend 2\n", "ocre 1 ok\n\n"}, {0}};

	close(output[0]);
	output[0] = -1;
	start_daemon(script);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, call(true, NULL), error.text);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
}

/* The same, but there is something to write when the reader ends. The signal for this would end us. */
static void test_output_closed(void)
{
	static const struct step script[] = {
		{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "data 1 3\nabc"}, {"end 1\n", "ocre 1 ok\n\n"}, {0}};
	struct worker worker;

	/* A pipe would not tell that it is writable again */

	close(output[0]);
	close(output[1]);
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, output));
	signal(SIGPIPE, SIG_DFL);

	while (send(output[1], "x", 1, MSG_DONTWAIT) > 0) {
	}

	start_daemon(script);
	worker_start(&worker, call_and_wait, NULL);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	close(output[0]);
	output[0] = -1;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, worker_join(&worker), error.text);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
}

/* Without space, a file is not complete. The daemon cannot know it, and says that everything is fine. */
static void test_output_is_full(void)
{
	static const struct step script[] = {
		{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "data 1 3\nabc"}, {"end 1\n", "ocre 1 ok\n\n"}, {0}};
	static const struct {
		enum ocre_ipc_request request;
		int result;
	} cases[] = {{OCRE_IPC_SAVE, -1}, {OCRE_IPC_LOGS, -1}, {OCRE_IPC_START, 0}};

	const int full = open("/dev/full", O_WRONLY | O_CLOEXEC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, full);
	TEST_ASSERT_EQUAL_INT(output[1], dup3(full, output[1], O_CLOEXEC));
	close(full);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		request.request = cases[i].request;
		start_daemon(script);
		TEST_ASSERT_EQUAL_INT(cases[i].result, call(true, NULL));
		TEST_ASSERT_EQUAL_STRING(cases[i].result ? "Failed to write the output: No space left on device" : NULL,
					 error.text);
		TEST_ASSERT_EQUAL_INT(0, worker_join(&daemon_thread));
		ocre_error_clear(&error);
		ocre_ipc_clear(&answer);
	}
}

static void test_not_running(void)
{
	char expected[200];

	close(listener);
	listener = -1;
	snprintf(expected, sizeof(expected),
		 "Failed to connect to the daemon at 'tcp://127.0.0.1:%s': Connection refused. Is it running?",
		 address.port);
	TEST_ASSERT_EQUAL_INT(-1, call(false, NULL));
	TEST_ASSERT_EQUAL_STRING(expected, error.text);
}

static void test_listen_fails(void)
{
	struct ocre_ipc_address same = address;
	char expected[200];

	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_tcp_listen(&same, &error));
	snprintf(expected, sizeof(expected), "Failed to listen on port %s of '127.0.0.1': Address already in use",
		 address.port);
	TEST_ASSERT_EQUAL_STRING(expected, error.text);
	ocre_error_clear(&error);

	/* This name does not exist, by definition */

	strcpy(same.host, "device.invalid");
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_tcp_listen(&same, &error));
	TEST_ASSERT_EQUAL_INT(0, strncmp(error.text, "Failed to find 'device.invalid': ", 33));
}

static void test_no_memory(void)
{
	static const struct step script[] = {{"\n\n", "ocre 1 ok\n\n"}, {"more 2", "ocre 1 ok\n\n"}, {0}};

	/* It fails with a reason, until there is enough. The numbers of the allocations are not important. */

	for (int i = 1;; i++) {
		start_daemon(script);
		fail_alloc_start(i);

		const int rc = call(true, NULL);
		const bool failed = fail_alloc_stop();

		if (!failed) {
			TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error.text);
			worker_join(&daemon_thread);
			break;
		}

		/* It could have failed before it was connected. The thread needs a client to end. */

		struct addrinfo *info = ocre_ipc_address_resolve(&address, 0, NULL);
		const int s = socket(info->ai_family, SOCK_STREAM, 0);

		TEST_ASSERT_EQUAL_INT(0, connect(s, info->ai_addr, info->ai_addrlen));
		freeaddrinfo(info);
		close(s);
		worker_join(&daemon_thread);
		ocre_ipc_clear(&answer);
		ocre_error_clear(&error);

		/* If the daemon had a client already, this one is still in the queue */

		fcntl(listener, F_SETFL, O_NONBLOCK);
		const int left = accept(listener, NULL, NULL);

		if (left >= 0) {
			close(left);
		}
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_without_files);
	RUN_TEST(test_with_files);
	RUN_TEST(test_refused);
	RUN_TEST(test_direct_files);
	RUN_TEST(test_many_requests);
	RUN_TEST(test_closed_between_requests);
	RUN_TEST(test_lost_after_a_request);
	RUN_TEST(test_last_answer);
	RUN_TEST(test_direct_files_between);
	RUN_TEST(test_lost);
	RUN_TEST(test_invalid_answer);
	RUN_TEST(test_cancelled);
	RUN_TEST(test_output_closed_before);
	RUN_TEST(test_output_closed);
	RUN_TEST(test_output_is_full);
	RUN_TEST(test_not_running);
	RUN_TEST(test_listen_fails);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
