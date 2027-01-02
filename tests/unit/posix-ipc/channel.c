/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/channel.h>

#include "make_pipe.h"
#include "../common/fail_alloc.h"

#define WINDOW		    OCRE_IPC_STREAM_WINDOW
#define MESSAGE_MAX	    100

/* How much the other end can send at the start, as it is in the messages */
#define TEXT_OF(number)	    #number
#define TEXT_OF_VALUE(name) TEXT_OF(name)
#define WINDOW_TEXT	    TEXT_OF_VALUE(OCRE_IPC_STREAM_WINDOW)

/* The channel under test, and the other end of its connection */
static struct ocre_ipc_channel *channel; /* A large one */
static int peer;

/* The files of the channel, and what the test uses to read them or to write to them */
static int files[OCRE_IPC_STDIO_COUNT];
static int ends[OCRE_IPC_STDIO_COUNT];

static void close_fd(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

void setUp(void)
{
	int sockets[2];

	peer = -1;
	memset(files, -1, sizeof(files));
	memset(ends, -1, sizeof(ends));
	channel = malloc(sizeof(*channel));
	TEST_ASSERT_NOT_NULL(channel);
	ocre_ipc_channel_open(channel, -1, NULL, MESSAGE_MAX);
	ignore_sigpipe();
	make_connection(sockets);
	channel->socket = sockets[0];
	peer = sockets[1];
	never_wait(sockets);
}

void tearDown(void)
{
	fail_alloc_stop();

	/* setUp() had no memory for it */

	if (!channel) {
		return;
	}

	const bool own = !channel->is_client;

	ocre_ipc_channel_close(channel);
	close_fd(&channel->socket);
	free(channel);
	channel = NULL;
	close_fd(&peer);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_fd(&ends[i]);
		files[i] = own ? -1 : files[i];
		close_fd(&files[i]);
	}
}

/* Do everything that is possible without a wait. Returns negative if the channel has failed. */
static int handle(struct ocre_ipc_channel *c)
{
	for (int i = 0; i < 1000; i++) {
		struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS];
		const size_t old_len = c->out_len;

		ocre_ipc_channel_get_events(c, pfds);

		const int count = poll(pfds, OCRE_IPC_CHANNEL_PFDS, 0);

		if (ocre_ipc_channel_handle(c, pfds)) {
			return -1;
		}

		if (!count && c->out_len == old_len) {
			return 0;
		}
	}

	TEST_FAIL_MESSAGE("The channel is never ready. It would use all the time of the processor.");

	return -1;
}

static void send_text(const char *text)
{
	TEST_ASSERT_EQUAL_INT(strlen(text), send(peer, text, strlen(text), 0));
}

/* There is exactly this text, and nothing after it */
static void assert_text(int fd, const char *expected)
{
	const size_t size = strlen(expected) + 1;
	char *text = malloc(size + 1);

	TEST_ASSERT_NOT_NULL(text);

	const ssize_t n = read(fd, text, size);

	text[n > 0 ? n : 0] = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, text);
	free(text);
}

/* What the channel has sent */
static void assert_sent(const char *expected)
{
	assert_text(peer, expected);
}

static void start(bool is_client)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int fds[2];
		const bool written = (i != 0) == is_client;

		make_short_pipe(fds);
		never_wait(fds);
		files[i] = fds[written ? 1 : 0];
		ends[i] = fds[written ? 0 : 1];
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_start(channel, files, is_client));
}

static void start_after_message(bool is_client)
{
	send_text("ocre 1 ok\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	start(is_client);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
}

static void assert_read(int i, const char *expected)
{
	assert_text(ends[i], expected);
}

static void assert_error(int error)
{
	TEST_ASSERT_EQUAL_INT(-1, handle(channel));
	TEST_ASSERT_EQUAL_INT(error, channel->error);
}

static void test_message(void)
{
	static const char text[] = "ocre 1 kill\nid=a\n\n";

	/* Each byte alone. It is only complete after the last one. */

	for (size_t i = 0; i < strlen(text); i++) {
		TEST_ASSERT_FALSE(channel->has_message);
		TEST_ASSERT_EQUAL_INT(1, send(peer, text + i, 1, 0));
		TEST_ASSERT_EQUAL_INT(0, handle(channel));
	}

	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(strlen(text), channel->message_len);
	TEST_ASSERT_EQUAL_MEMORY(text, channel->message, strlen(text));
}

static void test_message_too_large(void)
{
	char text[2 * MESSAGE_MAX];

	/* The other end gets an answer, without the need to send all of it */

	memset(text, 'a', sizeof(text));
	memcpy(text, "ocre ", 5);
	TEST_ASSERT_EQUAL_INT(MESSAGE_MAX, send(peer, text, MESSAGE_MAX, 0));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_FALSE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(1, send(peer, text, 1, 0));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(MESSAGE_MAX + 1, channel->message_len);
}

/* It would never send the end of a message, and wait for us */
static void test_not_a_message(void)
{
	static const char *const texts[] = {"GET /", "\x16\x03\x01", "o ", "ocre-", "\n"};

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		send_text(texts[i]);
		TEST_ASSERT_EQUAL_INT(0, handle(channel));
		TEST_ASSERT_TRUE_MESSAGE(channel->has_message, texts[i]);
		tearDown();
		setUp();
	}

	send_text("ocre");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_FALSE(channel->has_message);
}

/* Without streams, a client can send what it wants, but this has no effect */
static void test_ignored(void)
{
	send_text("ocre 1 info\n\nand more");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(strlen("ocre 1 info\n\n"), channel->message_len);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_start(channel, NULL, false));
	send_text("data 0 5\nhello");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_EQUAL_INT(4, ocre_ipc_channel_send(channel, "done", 4));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("done");
	close_fd(&peer);
	assert_error(0);
}

static void test_daemon(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");

	/* Nothing without a window, also if there is something */

	TEST_ASSERT_EQUAL_INT(5, write(ends[1], "hello", 5));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("");

	send_text("more 1 3\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("data 1 3\nhel");
	send_text("more 1 100\nmore 2 100\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("data 1 2\nlo");

	/* The input, also with an empty line and with the beginning of a message */

	send_text("data 0 6\nocre \ndata 0 1\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(0, "ocre \n\n");
	send_text("data 0 3\nend");
	send_text("end 0\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(0, "end");
	TEST_ASSERT_EQUAL_INT(0, read(ends[0], files, 1));
	assert_sent("");

	/* The container has closed one of them */

	close_fd(&ends[2]);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("end 2\n");
}

static void test_client(void)
{
	start_after_message(true);
	assert_sent("more 1 " WINDOW_TEXT "\nmore 2 " WINDOW_TEXT "\n");

	TEST_ASSERT_EQUAL_INT(5, write(ends[0], "input", 5));
	close_fd(&ends[0]);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("");
	send_text("more 0 1024\ndata 1 4\nout\ndata 2 4\nerr\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("data 0 5\ninputend 0\n");
	assert_read(1, "out\n");
	assert_read(2, "err\n");

	/* The answer. This one is longer than the line of a block can be. */

	send_text("ocre 1 error a_reason_that_we_do_not_know_yet\nmess");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_FALSE(channel->has_message);
	send_text("age=Text\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_STRING_LEN("ocre 1 error a_reason_that_we_do_not_know_yet\nmessage=Text\n\n",
				     channel->message, channel->message_len);

	/* The files of the user are still open */

	ocre_ipc_channel_close(channel);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fcntl(files[1], F_GETFL));
}

/* As in "ocre logs web | head -n 1" */
static void test_client_output_closed(void)
{
	start_after_message(true);
	assert_sent("more 1 " WINDOW_TEXT "\nmore 2 " WINDOW_TEXT "\n");
	close_fd(&ends[1]);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("end 1\n");

	/* This was already on its way, and the other stream still works */

	send_text("data 1 4\nlostdata 2 3\nerr");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(2, "err");
}

/* The daemon closes the connection after the answer, and somebody reads our output slowly */
static void test_client_writes_everything(void)
{
	const size_t size = WINDOW / 4;
	char line[32];
	char *block = malloc(size);
	char *text = malloc(2 * size);
	size_t len = 0;

	TEST_ASSERT_TRUE(block && text);

	start_after_message(true);
	memset(block, 'x', size);
	snprintf(line, sizeof(line), "data 1 %zu\n", size);

	for (int i = 0; i < 4; i++) {
		send_text(line);

		/* Not every system has space for all of it in the connection */

		for (size_t sent = 0; sent < size;) {
			const ssize_t n = send(peer, block + sent, size - sent, 0);

			TEST_ASSERT_GREATER_THAN_INT(0, n);
			sent += n;
			TEST_ASSERT_EQUAL_INT(0, handle(channel));
		}
	}

	send_text("ocre 1 ok\n\n");
	close_fd(&peer);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);

	while (!ocre_ipc_channel_is_written(channel)) {
		ssize_t n = read(ends[1], text, 2 * size);

		TEST_ASSERT_GREATER_THAN_INT(0, n);
		len += n;
		TEST_ASSERT_EQUAL_INT(0, handle(channel));
	}

	for (ssize_t n; (n = read(ends[1], text, 2 * size)) > 0;) {
		len += n;
	}

	TEST_ASSERT_EQUAL_INT(4 * size, len);
	free(text);
	free(block);
}

static void test_daemon_output_closed(void)
{
	start_after_message(false);
	send_text("more 1 100\nend 1\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_EQUAL_INT(-1, write(ends[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(EPIPE, errno);

	/* A window for it could already be on its way */

	send_text("more 1 100\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
}

/* Nothing else comes after it, so this must not wait for something more */
static void test_end_alone(void)
{
	char byte;

	start_after_message(false);
	send_text("data 0 1\nx");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(0, "x");
	send_text("end 0\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_EQUAL_INT(0, read(ends[0], &byte, 1));
}

/* The container does not read, or does not want any input */
static void test_daemon_input_closed(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");
	close_fd(&ends[0]);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("end 0\n");
	send_text("data 0 4\nlostend 0\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
}

/* Copy a lot from one end to the other. The pipes and the connection are too small for it, so everything has to wait at
 * some time, and nobody can send more than allowed.
 */
static void test_large_streams(void)
{
	struct ocre_ipc_channel *client = malloc(sizeof(*client));
	const size_t size = 3 * WINDOW;
	char *expected = malloc(size);
	char *received = malloc(size + 1);
	size_t written = 0;
	size_t read_len = 0;
	int client_files[OCRE_IPC_STDIO_COUNT];
	int client_ends[OCRE_IPC_STDIO_COUNT];

	TEST_ASSERT_TRUE(client && expected && received);

	for (size_t i = 0; i < size; i++) {
		expected[i] = (char)(i * 7 + i / 251);
	}

	start(false);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int fds[2];

		make_short_pipe(fds);
		never_wait(fds);
		client_files[i] = fds[i == 0 ? 0 : 1];
		client_ends[i] = fds[i == 0 ? 1 : 0];
	}

	ocre_ipc_channel_open(client, peer, NULL, MESSAGE_MAX);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_start(client, client_files, true));

	/* Nobody reads the second output, and the container fills it. The first one is not affected. */

	while (write(ends[2], expected, 1000) > 0) {
	}

	while (read_len < size) {
		ssize_t n = write(ends[1], expected + written, size - written);

		written += n > 0 ? n : 0;
		TEST_ASSERT_EQUAL_INT(0, handle(channel));
		TEST_ASSERT_EQUAL_INT(0, handle(client));
		n = read(client_ends[1], received + read_len, size + 1 - read_len);
		TEST_ASSERT_TRUE(n > 0 || client->streams[1].len < WINDOW);
		read_len += n > 0 ? n : 0;
	}

	TEST_ASSERT_EQUAL_MEMORY(expected, received, size);

	/* The other direction */

	written = 0;
	read_len = 0;

	while (read_len < size) {
		ssize_t n = write(client_ends[0], expected + written, size - written);

		written += n > 0 ? n : 0;
		TEST_ASSERT_EQUAL_INT(0, handle(client));
		TEST_ASSERT_EQUAL_INT(0, handle(channel));
		n = read(ends[0], received + read_len, size + 1 - read_len);
		read_len += n > 0 ? n : 0;
	}

	TEST_ASSERT_EQUAL_MEMORY(expected, received, size);

	ocre_ipc_channel_close(client);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close(client_files[i]);
		close(client_ends[i]);
	}

	free(received);
	free(expected);
	free(client);
}

/* The streams have ended, and the client has only seen it after it has sent more. The next request comes after that. */
static void test_next_message(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");
	send_text("more 1 100\nmore 2 100\ndata 0 10\n01234");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(0, "01234");
	TEST_ASSERT_EQUAL_INT(4, write(ends[1], "last", 4));
	TEST_ASSERT_FALSE(ocre_ipc_channel_drain(channel));
	TEST_ASSERT_TRUE(ocre_ipc_channel_drain(channel));
	ocre_ipc_channel_finish(channel);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(-1, channel->streams[i].fd);
		close_fd(&ends[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("data 1 4\nlastend 2\nend 1\n");
	TEST_ASSERT_TRUE(ocre_ipc_channel_is_receiving(channel));

	/* The rest of the block, more input, and what belongs to the output. Nobody uses it, and nothing is sent. */

	send_text("56789data 0 6\nocre \nmore 2 5\nend 1\nen");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(ocre_ipc_channel_is_receiving(channel));
	send_text("d 0\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_FALSE(ocre_ipc_channel_is_receiving(channel));
	TEST_ASSERT_FALSE(channel->has_message);
	assert_sent("");

	send_text("ocre 1 st");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(ocre_ipc_channel_is_receiving(channel));
	send_text("art\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(14, channel->message_len);
	TEST_ASSERT_EQUAL_MEMORY("ocre 1 start\n\n", channel->message, 14);

	/* It has streams again, from the beginning. Now they do not end by themselves. */

	start(false);
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("more 0 " WINDOW_TEXT "\n");
	send_text("data 0 2\nabmore 1 1\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(0, "ab");
	assert_sent("");
	TEST_ASSERT_EQUAL_INT(2, write(ends[1], "xy", 2));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("data 1 1\nx");

	/* The next one has none */

	ocre_ipc_channel_finish(channel);
	send_text("ocre 1 info\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	ocre_ipc_channel_finish(channel);
	TEST_ASSERT_FALSE(channel->has_message);
	TEST_ASSERT_FALSE(ocre_ipc_channel_is_receiving(channel));
	send_text("ocre 1 volumes\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_EQUAL_INT(16, channel->message_len);
}

/* The next request is here before the client has the last answer. What we still have to send must not wait for it. */
static void test_send_while_paused(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");
	ocre_ipc_channel_finish(channel);
	send_text("ocre 1 info\n\nocre 1 volumes\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_size_t(11, ocre_ipc_channel_send(channel, "ocre 1 ok\n\n", 11));
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_sent("ocre 1 ok\n\n");

	/* The second one waits until we go on */

	TEST_ASSERT_EQUAL_INT(13, channel->message_len);
	ocre_ipc_channel_finish(channel);
	TEST_ASSERT_FALSE(channel->has_message);
	TEST_ASSERT_TRUE(ocre_ipc_channel_is_receiving(channel));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_channel_handle(channel, (struct pollfd[OCRE_IPC_CHANNEL_PFDS]){0}));
	TEST_ASSERT_EQUAL_INT(16, channel->message_len);
}

/* After the end of the streams, a client that sends too much is still wrong */
static void test_invalid_after_the_end(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");
	ocre_ipc_channel_finish(channel);
	send_text("data 0 99999\n");
	assert_error(EPROTO);
}

/* On the client, the next answer follows directly */
static void test_next_answer(void)
{
	start_after_message(true);
	assert_sent("more 1 " WINDOW_TEXT "\nmore 2 " WINDOW_TEXT "\n");
	send_text("data 1 3\noneocre 1 ok\na=1\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	assert_read(1, "one");
	TEST_ASSERT_TRUE(channel->has_message);
	ocre_ipc_channel_finish(channel);
	send_text("ocre 1 ok\na=2\n\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(channel->has_message);
	TEST_ASSERT_EQUAL_INT(15, channel->message_len);
	TEST_ASSERT_EQUAL_MEMORY("ocre 1 ok\na=2\n\n", channel->message, 15);
}

/* The container has ended, and somebody else still has the other end of its files */
static void test_drain(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");
	TEST_ASSERT_EQUAL_INT(5, write(ends[1], "hello", 5));
	TEST_ASSERT_FALSE(ocre_ipc_channel_drain(channel));
	send_text("more 1 2\nmore 2 10\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_FALSE(ocre_ipc_channel_drain(channel));
	assert_sent("data 1 2\nheend 2\n");
	send_text("more 1 10\n");
	TEST_ASSERT_EQUAL_INT(0, handle(channel));
	TEST_ASSERT_TRUE(ocre_ipc_channel_drain(channel));
	assert_sent("data 1 3\nlloend 1\n");
}

static void test_invalid_blocks(void)
{
	static const char *const for_daemon[] = {
		"\n",
		"hello\n",
		"data\n",
		"data \n",
		"data 0\n",
		"data 0 \n",
		"data 0 0\n",
		"data 0 -1\n",
		"data 0 +1\n",
		"data 0  1\n",
		"data 0 1 \n",
		"data 0 1 1\n",
		"data 0 0x1\n",
		"data 3 1\n",
		"data 00000000000000000000000000000000000",
		"data 1 1\n",	  /* It is an output */
		"data 0 16385\n", /* The window is smaller */
		"data 0 99999999999999\n",
		"end 0\ndata 0 1\n",
		"end\n",
		"end 3\n",
		"end 0 1\n",
		"more 0 1\n", /* It is the input */
		"more 1 1048577\n",
		"more 1 1048576\nmore 1 1\n",
		"more 1 1\r\n",
		"DATA 0 1\n",
		"ocre 1 info\n\n",
	};

	for (size_t i = 0; i < sizeof(for_daemon) / sizeof(for_daemon[0]); i++) {
		start_after_message(false);
		send_text(for_daemon[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, handle(channel), for_daemon[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(EPROTO, channel->error, for_daemon[i]);
		tearDown();
		setUp();
	}
}

static void test_other_end_gone(void)
{
	start_after_message(false);
	assert_sent("more 0 " WINDOW_TEXT "\n");

	/* What was already sent still arrives */

	send_text("data 0 5\nhello");
	close_fd(&peer);
	assert_error(0);
	assert_read(0, "hello");
}

/* It did not even read what it got */
static void test_other_end_crashed(void)
{
	start_after_message(false);
	close_fd(&peer);
	assert_error(0);
}

static void test_no_memory(void)
{
	start_after_message(false);
	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_channel_start(channel, files, false));
	TEST_ASSERT_TRUE(fail_alloc_stop());

	tearDown();
	setUp();
	fail_alloc_start(1);
	send_text("ocre");
	assert_error(ENOMEM);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_message);
	RUN_TEST(test_message_too_large);
	RUN_TEST(test_not_a_message);
	RUN_TEST(test_ignored);
	RUN_TEST(test_daemon);
	RUN_TEST(test_end_alone);
	RUN_TEST(test_client);
	RUN_TEST(test_client_output_closed);
	RUN_TEST(test_client_writes_everything);
	RUN_TEST(test_daemon_output_closed);
	RUN_TEST(test_daemon_input_closed);
	RUN_TEST(test_large_streams);
	RUN_TEST(test_next_message);
	RUN_TEST(test_send_while_paused);
	RUN_TEST(test_invalid_after_the_end);
	RUN_TEST(test_next_answer);
	RUN_TEST(test_drain);
	RUN_TEST(test_invalid_blocks);
	RUN_TEST(test_other_end_gone);
	RUN_TEST(test_other_end_crashed);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
