/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/ipc/channel.h>

/* The beginning of each message, and of no block */
#define MAGIC	      "ocre "

#define MESSAGE_CHUNK 1024

/* Enough for "data 2 1048576\n" */
#define HEADER_MAX    20

/* Nobody needs a larger window. This is far from an overflow. */
#define WINDOW_MAX    (1024 * 1024)

/* Each stream can need "more" and "end" */
#define LINES_SIZE    (OCRE_IPC_STDIO_COUNT * 2 * HEADER_MAX)

_Static_assert(OCRE_IPC_CHANNEL_LINES >= LINES_SIZE + HEADER_MAX, "There is no space for the lines");
_Static_assert(OCRE_IPC_STREAM_WINDOW <= WINDOW_MAX, "The other end refuses this window");

/* Zephyr does not have it, because there are no signals */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static size_t min(size_t a, size_t b)
{
	return a < b ? a : b;
}

void ocre_ipc_channel_open(struct ocre_ipc_channel *channel, int socket, struct ocre_platform_tls *tls,
			   size_t message_max)
{
	memset(channel, 0, sizeof(*channel));

	channel->socket = socket;
	channel->tls = tls;
	channel->tls_status = tls ? OCRE_PLATFORM_TLS_WANT_WRITE : OCRE_PLATFORM_TLS_READY;
	channel->message_max = message_max;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		channel->streams[i].fd = -1;
	}
}

/* Nothing more can be copied. The files of the user stay open. */
static void close_file(const struct ocre_ipc_channel *channel, struct ocre_ipc_stream *stream)
{
	if (stream->fd >= 0 && !channel->is_client) {
		close(stream->fd);
	}

	stream->fd = -1;
	stream->len = 0;
}

/* The other end does not know yet that there is nothing to copy anymore. So it is still known what it can send. */
static void end_streams(struct ocre_ipc_channel *channel)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		struct ocre_ipc_stream *stream = &channel->streams[i];

		close_file(channel, stream);
		free(stream->data);
		stream->data = NULL;
		stream->send_end = false;
	}
}

static void close_streams(struct ocre_ipc_channel *channel)
{
	end_streams(channel);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		channel->streams[i] = (struct ocre_ipc_stream){.fd = -1};
	}
}

void ocre_ipc_channel_shutdown(const struct ocre_ipc_channel *channel)
{
	if (channel->tls && channel->tls_status == OCRE_PLATFORM_TLS_READY) {
		ocre_platform_tls_shutdown(channel->tls);
	}

	shutdown(channel->socket, SHUT_WR);
}

void ocre_ipc_channel_close(struct ocre_ipc_channel *channel)
{
	close_streams(channel);
	ocre_platform_tls_close(channel->tls);
	channel->tls = NULL;
	free(channel->message);
	channel->message = NULL;
	channel->has_message = false;
}

static int fail(struct ocre_ipc_channel *channel, int error)
{
	channel->error = error;

	return -1;
}

/* Remove what was used from the beginning of a buffer */
static void consume(char *data, size_t *len, size_t count)
{
	*len -= count;
	memmove(data, data + count, *len);
}

static int add_to_message(struct ocre_ipc_channel *channel, const char *data, size_t len)
{
	if (channel->message_len + len > channel->message_size) {
		const size_t size = 2 * channel->message_size + len + MESSAGE_CHUNK;
		char *message = realloc(channel->message, size);

		if (!message) {
			return fail(channel, ENOMEM);
		}

		channel->message = message;
		channel->message_size = size;
	}

	memcpy(channel->message + channel->message_len, data, len);
	channel->message_len += len;

	return 0;
}

/* What comes after the message stays in the buffer */
static int receive_message(struct ocre_ipc_channel *channel)
{
	const size_t old_len = channel->message_len;
	const size_t count = min(channel->in_len, channel->message_max + 1 - old_len);

	if (add_to_message(channel, channel->in, count)) {
		return -1;
	}

	const size_t end = ocre_ipc_find_end(channel->message, channel->message_len);

	if (end) {
		channel->message_len = end;
	}

	consume(channel->in, &channel->in_len, channel->message_len - old_len);

	/* If this is something else, do not wait for the end that never comes */

	const size_t magic_len = min(channel->message_len, strlen(MAGIC));

	if (end || channel->message_len > channel->message_max || memcmp(channel->message, MAGIC, magic_len)) {
		channel->has_message = true;
		channel->state = OCRE_IPC_CHANNEL_PAUSED;
	}

	return 0;
}

/* Read a number that ends with this character. Returns what comes after it, or NULL. */
static const char *read_number(const char *text, char end, size_t *number)
{
	*number = 0;

	if (*text < '0' || *text > '9') {
		return NULL;
	}

	for (; *text >= '0' && *text <= '9'; text++) {
		*number = 10 * *number + (*text - '0');

		if (*number > WINDOW_MAX) {
			return NULL;
		}
	}

	return *text == end ? text + 1 : NULL;
}

/* The line of a block, without its end */
static int handle_line(struct ocre_ipc_channel *channel, const char *line)
{
	size_t number;
	size_t size = 0;
	const bool is_end = !strncmp(line, "end ", 4);
	const bool is_data = !strncmp(line, "data ", 5);
	const bool is_more = !strncmp(line, "more ", 5);

	if (!is_end && !is_data && !is_more) {
		return fail(channel, EPROTO);
	}

	const char *rest = read_number(line + (is_end ? 4 : 5), is_end ? '\0' : ' ', &number);

	if (!rest || number >= OCRE_IPC_STDIO_COUNT || (!is_end && (!read_number(rest, '\0', &size) || !size))) {
		return fail(channel, EPROTO);
	}

	struct ocre_ipc_stream *stream = &channel->streams[number];

	if (is_data) {
		if (!stream->receives || stream->ended || size > stream->window) {
			return fail(channel, EPROTO);
		}

		stream->window -= size;
		channel->block_stream = number;
		channel->block_left = size;
	} else if (is_more) {
		if (stream->receives || stream->window + size > WINDOW_MAX) {
			return fail(channel, EPROTO);
		}

		stream->window += size;
	} else if (stream->receives) { /* What is still in the buffer has to be written first */

		stream->ended = true;

		if (!stream->len) {
			close_file(channel, stream);
		}
	} else {
		/* Nobody reads this anymore */

		close_file(channel, stream);
	}

	return 0;
}

static void receive_data(struct ocre_ipc_channel *channel)
{
	struct ocre_ipc_stream *stream = &channel->streams[channel->block_stream];
	const size_t count = min(channel->in_len, channel->block_left);

	/* The window is the free space of the buffer, so there is enough. If nobody reads it anymore, it is lost. */

	for (size_t i = 0; i < count && stream->fd >= 0; i++) {
		stream->data[(stream->start + stream->len++) % OCRE_IPC_STREAM_WINDOW] = channel->in[i];
	}

	channel->block_left -= count;
	consume(channel->in, &channel->in_len, count);
}

static int receive_line(struct ocre_ipc_channel *channel)
{
	bool complete = false;
	size_t used = 0;

	while (used < channel->in_len && !complete) {
		if (channel->line_len == sizeof(channel->line) - 1) {
			return fail(channel, EPROTO);
		}

		const char c = channel->in[used++];

		complete = c == '\n';
		channel->line[channel->line_len++] = complete ? '\0' : c;

		if ((channel->is_client || channel->finished) && channel->line_len == strlen(MAGIC) &&
		    !memcmp(channel->line, MAGIC, strlen(MAGIC))) {
			/* This is the answer, or the next request, so there are no more blocks */

			consume(channel->in, &channel->in_len, used);
			channel->line_len = 0;
			channel->message_len = 0;
			channel->state = OCRE_IPC_CHANNEL_MESSAGE;

			return add_to_message(channel, MAGIC, strlen(MAGIC));
		}
	}

	consume(channel->in, &channel->in_len, used);

	if (!complete) {
		return 0;
	}

	channel->line_len = 0;

	return handle_line(channel, channel->line);
}

/* Handle everything in the buffer that belongs to us */
static int process(struct ocre_ipc_channel *channel)
{
	int rc = 0;

	while (!rc && channel->in_len && channel->state != OCRE_IPC_CHANNEL_PAUSED) {
		if (channel->state == OCRE_IPC_CHANNEL_MESSAGE) {
			rc = receive_message(channel);
		} else if (channel->state == OCRE_IPC_CHANNEL_IGNORE) {
			channel->in_len = 0;
		} else if (channel->block_left) {
			receive_data(channel);
		} else {
			rc = receive_line(channel);
		}
	}

	return rc;
}

static int receive(struct ocre_ipc_channel *channel)
{
	char *end = channel->in + channel->in_len;
	const size_t room = sizeof(channel->in) - channel->in_len;

	if (!room) {
		return 0;
	}

	const ssize_t n =
		channel->tls ? ocre_platform_tls_receive(channel->tls, end, room) : recv(channel->socket, end, room, 0);
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
		return 0;
	}

	if (n <= 0) {
		/* The connection is also reset if the other end did not read everything before it was closed */

		return fail(channel, n < 0 && errno != ECONNRESET ? errno : 0);
	}

	channel->in_len += n;

	return process(channel);
}

int ocre_ipc_channel_start(struct ocre_ipc_channel *channel, const int files[OCRE_IPC_STDIO_COUNT], bool is_client)
{
	close_streams(channel);

	channel->has_message = false;
	channel->finished = false;
	channel->is_client = is_client;
	channel->state = OCRE_IPC_CHANNEL_IGNORE;

	if (!files) {
		return 0;
	}

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		struct ocre_ipc_stream *stream = &channel->streams[i];

		stream->receives = (i != 0) == is_client;

		if (stream->receives) {
			stream->data = malloc(OCRE_IPC_STREAM_WINDOW);
			stream->grant = OCRE_IPC_STREAM_WINDOW;

			if (!stream->data) {
				close_streams(channel);
				return -1;
			}
		}
	}

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		channel->streams[i].fd = files[i];
	}

	channel->state = OCRE_IPC_CHANNEL_BLOCKS;

	return 0;
}

void ocre_ipc_channel_finish(struct ocre_ipc_channel *channel)
{
	end_streams(channel);

	/* A connection can wait for a long time for the next message */

	free(channel->message);
	channel->message = NULL;
	channel->message_size = 0;
	channel->message_len = 0;
	channel->has_message = false;
	channel->draining = false;
	channel->collecting = false;
	channel->read_little = false;
	channel->write_error = 0;
	channel->finished = true;

	if (channel->state != OCRE_IPC_CHANNEL_BLOCKS) {
		channel->state = OCRE_IPC_CHANNEL_MESSAGE;
	}
}

bool ocre_ipc_channel_is_receiving(const struct ocre_ipc_channel *channel)
{
	return channel->message_len || channel->line_len || channel->block_left || channel->in_len;
}

/* How much of a stream still fits, next to all the lines that could be needed */
static size_t get_room(const struct ocre_ipc_channel *channel)
{
	const size_t used = channel->out_len + LINES_SIZE + HEADER_MAX;

	return used < sizeof(channel->out) ? sizeof(channel->out) - used : 0;
}

void ocre_ipc_channel_get_events(const struct ocre_ipc_channel *channel, struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS])
{
	/* After a message, the other end should not send anything before we go on. The client still has to write what
	 * came before it, and the daemon could already have closed the connection. For the daemon, it can be the next
	 * request, before the client has the complete answer to the last one.
	 */

	const bool paused = channel->state == OCRE_IPC_CHANNEL_PAUSED;
	const bool wants_write = channel->tls_status == OCRE_PLATFORM_TLS_READY
					 ? channel->out_len
					 : channel->tls_status == OCRE_PLATFORM_TLS_WANT_WRITE;

	pfds[0] = (struct pollfd){
		.fd = paused && (channel->is_client || !wants_write) ? -1 : channel->socket,
		.events = (paused ? 0 : POLLIN) | (wants_write ? POLLOUT : 0),
	};

	/* poll() always tells if the other end of a pipe is closed. This is only interesting for the files that we
	 * write to. For the others, there can still be something to read, but not now.
	 */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		const struct ocre_ipc_stream *stream = &channel->streams[i];
		const bool wanted = stream->receives || (!channel->collecting && stream->window && get_room(channel));

		pfds[1 + i] = (struct pollfd){
			.fd = wanted ? stream->fd : -1,
			.events = !stream->receives ? POLLIN
				  : stream->len	    ? POLLOUT
						    : 0,
		};
	}
}

/* Write what was received to the file. Returns false if nobody reads the file anymore. */
static bool write_file(struct ocre_ipc_channel *channel, struct ocre_ipc_stream *stream, short revents)
{
	if (!stream->len || !(revents & POLLOUT)) {
		return !(revents & (POLLERR | POLLHUP | POLLNVAL));
	}

	const size_t count = min(min(stream->len, OCRE_IPC_STREAM_WINDOW - stream->start), OCRE_IPC_STREAM_CHUNK);

	ssize_t n = write(stream->fd, stream->data + stream->start, count);
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
		return true;
	}

	if (n < 0) {
		channel->write_error = channel->write_error || errno == EPIPE ? channel->write_error : errno;
		return false;
	}

	stream->start = (stream->start + n) % OCRE_IPC_STREAM_WINDOW;
	stream->len -= n;
	stream->grant += n;

	return true;
}

/* Send what is in the file. The header goes in front of it, but has the size. */
static void read_file(struct ocre_ipc_channel *channel, int i)
{
	char header[HEADER_MAX];
	struct ocre_ipc_stream *stream = &channel->streams[i];
	const size_t count = min(min(stream->window, get_room(channel)), OCRE_IPC_STREAM_CHUNK);
	char *end = channel->out + channel->out_len;

	if (stream->fd < 0 || !count) {
		return;
	}

	ssize_t n = read(stream->fd, end + HEADER_MAX, count);
	if (n < 0 && (errno == EINTR || (errno == EAGAIN && !channel->draining))) {
		return;
	}

	if (n <= 0) {
		/* If it is a pseudo-terminal, the end is an error */

		close_file(channel, stream);
		stream->send_end = true;
		return;
	}

	const int len = snprintf(header, sizeof(header), "data %d %zd\n", i, n);

	channel->read_little = (size_t)n < count;
	memcpy(end, header, len);
	memmove(end + len, end + HEADER_MAX, n);
	channel->out_len += len + n;
	stream->window -= n;
}

/* There is always space for these, except if the other end does not read. Then they have to wait. */
static void add_lines(struct ocre_ipc_channel *channel)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		struct ocre_ipc_stream *stream = &channel->streams[i];

		if (channel->out_len + 2 * HEADER_MAX > sizeof(channel->out)) {
			return;
		}

		/* Not for each byte. The sender never has to wait for this, because it can still send the rest. */

		if (stream->fd >= 0 && !stream->ended && stream->grant >= OCRE_IPC_STREAM_WINDOW / 2) {
			channel->out_len += snprintf(channel->out + channel->out_len, HEADER_MAX, "more %d %zu\n", i,
						     stream->grant);
			stream->window += stream->grant;
			stream->grant = 0;
		}

		if (stream->send_end) {
			channel->out_len += snprintf(channel->out + channel->out_len, HEADER_MAX, "end %d\n", i);
			stream->send_end = false;
		}
	}
}

static int flush(struct ocre_ipc_channel *channel)
{
	if (!channel->out_len) {
		return 0;
	}

	const ssize_t n = channel->tls ? ocre_platform_tls_send(channel->tls, channel->out, channel->out_len)
				       : send(channel->socket, channel->out, channel->out_len, MSG_NOSIGNAL);
	if (n >= 0) {
		consume(channel->out, &channel->out_len, n);
		return 0;
	}

	if (errno == EPIPE || errno == ECONNRESET) {
		/* Its last message can still be there. After that, we see that it is closed. */

		channel->out_len = 0;
		return 0;
	}

	return errno == EAGAIN || errno == EINTR ? 0 : fail(channel, errno);
}

/* Copy between the files and the buffers */
static void handle_files(struct ocre_ipc_channel *channel, const struct pollfd pfds[OCRE_IPC_STDIO_COUNT])
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		struct ocre_ipc_stream *stream = &channel->streams[i];

		if (stream->fd < 0) {
			continue;
		}

		if (!stream->receives) {
			if (pfds[i].revents || channel->draining) {
				read_file(channel, i);
			}
			continue;
		}

		const bool is_read = write_file(channel, stream, pfds[i].revents);

		if (!is_read || (stream->ended && !stream->len)) {
			/* If there could be more, tell the other end that nobody wants it */

			stream->send_end = !stream->ended;
			close_file(channel, stream);
		}
	}
}

/* Returns 1 when it is done, 0 if it has to continue later, and negative on failure */
static int check_key(struct ocre_ipc_channel *channel)
{
	if (channel->tls_status == OCRE_PLATFORM_TLS_READY) {
		return 1;
	}

	channel->tls_status = ocre_platform_tls_handshake(channel->tls);

	if (channel->tls_status == OCRE_PLATFORM_TLS_WANT_READ || channel->tls_status == OCRE_PLATFORM_TLS_WANT_WRITE) {
		return 0;
	}

	return channel->tls_status == OCRE_PLATFORM_TLS_READY ? 1 : fail(channel, 0);
}

int ocre_ipc_channel_handle(struct ocre_ipc_channel *channel, const struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS])
{
	const int rc = check_key(channel);

	if (rc <= 0) {
		return rc;
	}

	/* First what came together with the last message */

	if (process(channel)) {
		return -1;
	}

	/* Before we can see that the connection is closed. So what came before that is not lost. */

	channel->read_little = false;
	handle_files(channel, pfds + 1);

	/* With encryption, there can be more than what fits at once, and poll() would not tell it */

	bool readable = pfds[0].revents & ~POLLOUT;

	while (readable || (channel->tls && channel->state != OCRE_IPC_CHANNEL_PAUSED &&
			    ocre_platform_tls_has_data(channel->tls))) {
		if (receive(channel)) {
			return -1;
		}

		readable = false;
	}

	add_lines(channel);

	return flush(channel);
}

bool ocre_ipc_channel_is_written(const struct ocre_ipc_channel *channel)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (channel->streams[i].len) {
			return false;
		}
	}

	return true;
}

size_t ocre_ipc_channel_send(struct ocre_ipc_channel *channel, const char *data, size_t len)
{
	const size_t count = min(len, sizeof(channel->out) - channel->out_len);

	memcpy(channel->out + channel->out_len, data, count);
	channel->out_len += count;

	return count;
}

bool ocre_ipc_channel_drain(struct ocre_ipc_channel *channel)
{
	bool done = true;

	channel->draining = true;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (!channel->streams[i].receives) {
			read_file(channel, i);
			done = done && channel->streams[i].fd < 0;
		}
	}

	add_lines(channel);

	return done;
}
