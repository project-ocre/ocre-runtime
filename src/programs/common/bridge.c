/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

#include <ocre/local_host.h>
#include <ocre/platform/local.h>

#include "bridge.h"

/* How long the client can take to prove that it has the key */
#define KEY_TIMEOUT_MS	  5000

/* How long the client can take to send the request, or to receive the next part of the answer */
#define CLIENT_TIMEOUT_MS 10000

/* A program often writes each line on its own, and each block needs a packet, with its encryption. On a small device,
 * this takes several milliseconds, and the container cannot run in this time. So after a short output was sent, wait a
 * moment, and send what comes in it together.
 */
#define COLLECT_MS	  10

/* The client should close the connection first. The end that does this has to remember the connection for some time,
 * and a small device only has a few of them. If the client does not do it after the last answer, we begin.
 */
#define FINISH_TIMEOUT_MS 500

/* How long the client can take to close the connection after we did */
#define CLOSE_TIMEOUT_MS  2000

/* The same if we do not want another request. The client normally does nothing then, so it does not close the
 * connection, and somebody else is waiting for the place. It is only for a request that is on the way: on a connection
 * that is closed completely, the client could lose the message that we did not read it.
 */
#define REFUSE_TIMEOUT_MS 300

/* How long the server can take to end its work after the client is gone. A container that goes on keeps the files, so
 * there has to be a limit.
 */
#define LEAVE_TIMEOUT_MS  2000

struct ocre_bridge {
	const struct ocre_bridge_ops *ops;
	int64_t deadline;
	int64_t collect_until; /* While the channel is collecting. Zero if this time did not begin yet. */

	enum {
		CHECKING,  /* The key */
		RECEIVING, /* The request */
		WAITING,   /* The server does what the client wants, and there can be streams */
		ANSWERING, /* The answer of the server goes to the client */
		FINISHED,  /* The last answer was sent, and the client should close the connection */
		CLOSING,   /* We have closed our end, but the client maybe did not read everything yet */
		LEAVING,   /* The client is gone, and the server knows it, but still uses the files */
	} state;

	int local; /* The connection to the server. Negative if there is none. */

	bool single;	    /* Only one request */
	bool ending;	    /* No more requests, after the current one */
	bool closing;	    /* The answer is that we close the connection */
	bool keep;	    /* Another request can follow after this answer */
	bool served;	    /* There was a request */
	bool asked;	    /* The server got one */
	int64_t idle_since; /* INT64_MAX if it is not idle */

	/* If the server cannot be asked, this is the answer. Otherwise NULL. */
	char *answer;
	size_t answer_len;
	size_t answer_sent;

	char answer_end[2]; /* The last bytes of any answer. If it is complete, this is the empty line. */

	struct ocre_ipc_channel channel;
};

static void close_fd(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

static int make_non_blocking(int fd)
{
	const int flags = fcntl(fd, F_GETFL);

	return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void start_answering(struct ocre_bridge *bridge, bool keep, int64_t now)
{
	if (keep) {
		ocre_ipc_channel_finish(&bridge->channel);
	} else {
		/* Do not even look at what comes */

		ocre_ipc_channel_start(&bridge->channel, NULL, false);
	}

	bridge->keep = keep;
	bridge->state = ANSWERING;
	bridge->deadline = now + CLIENT_TIMEOUT_MS;
	memset(bridge->answer_end, 0, sizeof(bridge->answer_end));
}

/* Answer without the server. The message is the answer. */
static void refuse(struct ocre_bridge *bridge, const struct ocre_ipc_message *answer, int64_t now)
{
	/* If there is no memory, the connection is closed without an answer */

	start_answering(bridge, !ocre_ipc_is_last(answer->error), now);
	bridge->answer_sent = 0;
	ocre_ipc_encode(answer, true, &bridge->answer, &bridge->answer_len);
}

/* The client did not send a request, or we did not read it. So it can send it again, on another connection. */
static void refuse_next(struct ocre_bridge *bridge, int64_t now)
{
	const struct ocre_ipc_message answer = {.error = OCRE_IPC_ERROR_CLOSING};

	refuse(bridge, &answer, now);
	bridge->closing = true;
	bridge->idle_since = INT64_MAX;
}

static void refuse_with(struct ocre_bridge *bridge, enum ocre_ipc_error error, const char *text, int64_t now)
{
	struct ocre_ipc_message answer = {.error = error};

	ocre_ipc_add(&answer, "message", text);
	refuse(bridge, &answer, now);
	ocre_ipc_clear(&answer);
}

/* Get the request for the server, which only knows files */
static void copy_request(const struct ocre_ipc_message *request, struct ocre_ipc_message *copy)
{
	static const char *const ours[] = {"streams", "terminal_stdout", "terminal_stderr"};
	const char *field = NULL;

	*copy = (struct ocre_ipc_message){.request = request->request};

	while ((field = ocre_ipc_next(request, field))) {
		bool is_ours = false;
		const char *value = strchr(field, '=') + 1;

		for (size_t i = 0; i < sizeof(ours) / sizeof(ours[0]); i++) {
			is_ours = is_ours || ocre_ipc_value(field, ours[i]);
		}

		if (!is_ours) {
			/* All the names in the table are shorter */

			char name[32] = {0};

			memcpy(name, field, value - field - 1);
			ocre_ipc_add(copy, name, value);
		}
	}
}

/* Create the files of the client. The first array has the ends for us, and the second one the ones for the server. */
static int open_files(const struct ocre_bridge *bridge, const struct ocre_ipc_message *request,
		      int files[OCRE_IPC_STDIO_COUNT], int theirs[OCRE_IPC_STDIO_COUNT])
{
	static const char *const terminals[OCRE_IPC_STDIO_COUNT] = {NULL, "terminal_stdout", "terminal_stderr"};

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int ends[2];

		if (bridge->ops->open_pipe(bridge->ops->arg, ends,
					   terminals[i] && ocre_ipc_get(request, terminals[i]))) {
			return -1;
		}

		files[i] = ends[i == 0 ? 1 : 0];
		theirs[i] = ends[i == 0 ? 0 : 1];

		if (make_non_blocking(files[i])) {
			return -1;
		}
	}

	return 0;
}

/* Ask the server. On failure, there is a reason for the user. If nothing was sent, "asked" does not change. */
static const char *send_request(struct ocre_bridge *bridge, const struct ocre_ipc_message *request, const int *files,
				bool *asked)
{
	char *data = NULL;
	size_t len;
	const char *reason = NULL;
	struct ocre_ipc_message copy;

	copy_request(request, &copy);

	const enum ocre_ipc_error error = ocre_ipc_encode(&copy, false, &data, &len);

	ocre_ipc_clear(&copy);

	if (error) {
		return "Not enough memory for the request";
	}

	if (bridge->local < 0) {
		bridge->local = bridge->ops->connect(bridge->ops->arg);
	}

	*asked = true;

	/* If it was closed, there can still be an answer with the reason, such as too many commands */

	if (bridge->local < 0 ||
	    (ocre_platform_local_send(bridge->local, data, len, files, files ? OCRE_PLATFORM_LOCAL_FILES : 0) &&
	     errno != EPIPE && errno != ECONNRESET)) {
		reason = "Failed to send the request to the server";
	}

	free(data);

	return reason;
}

/* Returns true if somebody else in the network could read what comes. The connection can also be a local one. */
static bool is_public(const struct ocre_ipc_channel *channel)
{
	char address[INET6_ADDRSTRLEN];
	struct sockaddr_storage peer = {.ss_family = AF_UNSPEC};
	socklen_t len = sizeof(peer);

	if (channel->tls || getpeername(channel->socket, (struct sockaddr *)&peer, &len)) {
		return !channel->tls;
	}

	if (peer.ss_family == AF_UNIX) {
		return false;
	}

	const void *number = peer.ss_family == AF_INET6 ? (const void *)&((const struct sockaddr_in6 *)&peer)->sin6_addr
							: (const void *)&((const struct sockaddr_in *)&peer)->sin_addr;

	/* The client uses the same rule for the name or the address of the server */

	return !inet_ntop(peer.ss_family, number, address, sizeof(address)) || !ocre_is_local_host(address);
}

static void begin(struct ocre_bridge *bridge, const struct ocre_ipc_message *request, int64_t now)
{
	static const char accepted[] = "ocre 1 ok\n\n";
	int files[OCRE_IPC_STDIO_COUNT] = {-1, -1, -1};
	int theirs[OCRE_IPC_STDIO_COUNT] = {-1, -1, -1};
	const bool has_streams = ocre_ipc_get(request, "streams");
	const char *reason = NULL;
	bool asked = false;

	bridge->state = WAITING;
	bridge->served = true;
	bridge->idle_since = INT64_MAX;

	if (has_streams && (ocre_ipc_get(request, "direct_stdin") || ocre_ipc_get(request, "direct_stdout") ||
			    ocre_ipc_get(request, "direct_stderr"))) {
		refuse_with(bridge, OCRE_IPC_ERROR_MALFORMED,
			    "A container cannot use the files of a client itself if they are in the connection", now);
		return;
	}

	if (request->request == OCRE_IPC_LOGIN && is_public(&bridge->channel)) {
		refuse_with(bridge, OCRE_IPC_ERROR_FAILED,
			    "A password can only be sent with a key, because others could read it", now);
		return;
	}

	if (has_streams && open_files(bridge, request, files, theirs)) {
		reason = "Failed to create a pipe";
	}

	reason = reason ? reason : send_request(bridge, request, has_streams ? theirs : NULL, &asked);
	bridge->asked = bridge->asked || asked;

	/* The server has its own copies. Without this, we would never know that it has closed them. */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_fd(&theirs[i]);
	}

	if (!reason && ocre_ipc_channel_start(&bridge->channel, has_streams ? files : NULL, false)) {
		reason = "Not enough memory for the streams";
	}

	if (reason) {
		for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
			close_fd(&files[i]);
		}

		/* The server must not go on with a request that has failed for the client */

		if (asked || !bridge->ops->keeps_server) {
			close_fd(&bridge->local);
		}

		refuse_with(bridge, OCRE_IPC_ERROR_FAILED, reason, now);
	} else if (has_streams) {
		/* Nothing was sent before this, so there is enough space */

		ocre_ipc_channel_send(&bridge->channel, accepted, strlen(accepted));
	}
}

static void handle_request(struct ocre_bridge *bridge, int64_t now)
{
	struct ocre_ipc_message request;

	const bool is_allowed = !bridge->ops->is_allowed || bridge->ops->is_allowed(bridge->ops->arg);

	if (bridge->served && (bridge->ending || !is_allowed)) {
		/* On another connection, it gets the reason. If we are ending, it had begun before that. */

		refuse_next(bridge, now);
		return;
	}

	if (ocre_ipc_decode(bridge->channel.message, bridge->channel.message_len, false, &request)) {
		/* What we got is the answer */

		refuse(bridge, &request, now);
	} else {
		begin(bridge, &request, now);
	}

	ocre_ipc_clear(&request);
}

/* The client is gone. The server kills the container that belongs to it. Until then, the files have to stay open: if
 * the container saw the end of its input, or that nobody reads its output, it could end by itself before that, with
 * another exit status. Returns false if there are no files.
 */
static bool leave(struct ocre_bridge *bridge, int64_t now)
{
	struct ocre_ipc_channel *channel = &bridge->channel;

	close_fd(&bridge->local);
	ocre_platform_tls_close(channel->tls);
	channel->tls = NULL;
	close_fd(&channel->socket);
	bridge->state = LEAVING;
	bridge->deadline = now + LEAVE_TIMEOUT_MS;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (channel->streams[i].fd >= 0) {
			return true;
		}
	}

	return false;
}

/* Close the files that the server and the container do not use anymore. Returns false after the last one. */
static bool wait_for_files(struct ocre_bridge *bridge, const struct pollfd *pfds, int64_t now)
{
	bool open = false;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int *fd = &bridge->channel.streams[i].fd;

		if (pfds[i].revents) {
			close_fd(fd);
		}

		open = open || *fd >= 0;
	}

	return open && now < bridge->deadline;
}

struct ocre_bridge *ocre_bridge_create(const struct ocre_bridge_ops *ops, int socket, struct ocre_platform_tls *tls,
				       const struct ocre_ipc_message *request, int64_t now)
{
	struct ocre_bridge *bridge = calloc(1, sizeof(struct ocre_bridge));

	if (!bridge || make_non_blocking(socket)) {
		ocre_platform_tls_close(tls);
		free(bridge);
		return NULL;
	}

	bridge->ops = ops;
	bridge->local = -1;
	bridge->single = request;
	bridge->idle_since = INT64_MAX;
	bridge->state = tls ? CHECKING : RECEIVING;
	bridge->deadline = now + (tls ? KEY_TIMEOUT_MS : CLIENT_TIMEOUT_MS);

	ocre_ipc_channel_open(&bridge->channel, socket, tls, OCRE_IPC_REQUEST_MAX);

	if (ops->keeps_server) {
		/* From the beginning, so we also see when it ends */

		bridge->local = ops->connect(ops->arg);
	}

	if (request) {
		begin(bridge, request, now);
	}

	return bridge;
}

void ocre_bridge_destroy(struct ocre_bridge *bridge)
{
	/* First the connection to the server. If it only saw that a file is closed, it could take this for a client
	 * that does not read anymore, and tell it to the container.
	 */

	close_fd(&bridge->local);
	close_fd(&bridge->channel.socket);
	ocre_ipc_channel_close(&bridge->channel);
	free(bridge->answer);
	free(bridge);
}

int64_t ocre_bridge_get_events(struct ocre_bridge *bridge, struct pollfd pfds[OCRE_BRIDGE_PFDS], int64_t now)
{
	if (bridge->state == LEAVING) {
		/* Without events, poll() only tells that the other end is closed */

		for (int i = 0; i < OCRE_BRIDGE_PFDS; i++) {
			pfds[i] = (struct pollfd){.fd = -1};
		}

		for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
			pfds[1 + i].fd = bridge->channel.streams[i].fd;
		}

		return bridge->deadline;
	}

	/* Not when the output was read, because to send it can take longer than this time */

	if (bridge->channel.collecting && !bridge->collect_until) {
		bridge->collect_until = now + COLLECT_MS;
	}

	ocre_ipc_channel_get_events(&bridge->channel, pfds);

	/* The answer has to wait until the client has all the output, and until there is space for it */

	const bool is_read = (bridge->state == WAITING && !bridge->channel.draining) ||
			     (bridge->state == ANSWERING && !bridge->channel.out_len && !bridge->answer);

	/* Between two requests, this only tells that the server has ended */

	pfds[OCRE_IPC_CHANNEL_PFDS] = (struct pollfd){
		.fd = is_read || bridge->state == RECEIVING ? bridge->local : -1,
		.events = POLLIN,
	};

	if (bridge->state == ANSWERING && (bridge->answer || bridge->local < 0) && !bridge->channel.out_len) {
		/* The answer is ours, so there is nothing to wait for */

		return 0;
	}

	if (bridge->state == RECEIVING && bridge->channel.has_message) {
		/* The client did not wait for the end of the last answer */

		return 0;
	}

	if (bridge->state == WAITING) {
		return bridge->channel.collecting ? bridge->collect_until : INT64_MAX;
	}

	return bridge->deadline;
}

/* An empty line is only at the end of a message */
static bool is_complete(const struct ocre_bridge *bridge)
{
	return !memcmp(bridge->answer_end, "\n\n", 2);
}

static void send_answer(struct ocre_bridge *bridge, const char *data, size_t len)
{
	/* This is only called if nothing else has to be sent, so there is always space for something */

	const size_t count = ocre_ipc_channel_send(&bridge->channel, data, len);

	for (size_t i = count > 2 ? count - 2 : 0; i < count; i++) {
		bridge->answer_end[0] = bridge->answer_end[1];
		bridge->answer_end[1] = data[i];
	}

	bridge->answer_sent += count;
}

/* Give the next part of the answer to the client. Returns false after the last one. */
static bool copy_answer(struct ocre_bridge *bridge)
{
	char data[512];

	if (is_complete(bridge)) {
		return false;
	}

	if (bridge->answer) {
		send_answer(bridge, bridge->answer + bridge->answer_sent, bridge->answer_len - bridge->answer_sent);
		return true;
	}

	ssize_t n = bridge->local < 0 ? 0 : recv(bridge->local, data, sizeof(data), MSG_DONTWAIT);
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
		return true;
	}

	if (n <= 0) {
		close_fd(&bridge->local);
		return false;
	}

	send_answer(bridge, data, n);

	return true;
}

/* The client has the answer, or all that there is of it */
static void finish_answer(struct ocre_bridge *bridge, int64_t now)
{
	const bool complete = is_complete(bridge);

	free(bridge->answer);
	bridge->answer = NULL;

	if (!complete || !bridge->ops->keeps_server) {
		close_fd(&bridge->local);
	}

	if (bridge->closing) {
		/* The client maybe waits for nothing now, so it would not close the connection */

		ocre_ipc_channel_shutdown(&bridge->channel);
		bridge->state = CLOSING;
		bridge->deadline = now + REFUSE_TIMEOUT_MS;
	} else if (!complete || !bridge->keep) {
		bridge->state = FINISHED;
		bridge->deadline = now + FINISH_TIMEOUT_MS;
	} else if (bridge->single || (bridge->ops->keeps_server && (bridge->local < 0 || !bridge->asked))) {
		/* Without any request, the server would not know that the client is idle now, and that it can give its
		 * place to somebody else.
		 */

		refuse_next(bridge, now);
	} else {
		bridge->state = RECEIVING;
		bridge->deadline = now + CLIENT_TIMEOUT_MS;
	}
}

/* After an answer, the client has as much time as it wants to begin with the next request */
static void check_idle(struct ocre_bridge *bridge, int64_t now)
{
	if (ocre_ipc_channel_is_receiving(&bridge->channel)) {
		if (bridge->idle_since != INT64_MAX) {
			bridge->idle_since = INT64_MAX;
			bridge->deadline = now + CLIENT_TIMEOUT_MS;
		}

		return;
	}

	if (bridge->idle_since == INT64_MAX) {
		bridge->idle_since = now;
		bridge->deadline = INT64_MAX;
	}

	if (bridge->ending) {
		refuse_next(bridge, now);
	}
}

int64_t ocre_bridge_get_idle_since(const struct ocre_bridge *bridge)
{
	return bridge->idle_since;
}

bool ocre_bridge_end(struct ocre_bridge *bridge, int64_t now)
{
	bridge->ending = true;

	if (bridge->idle_since != INT64_MAX) {
		refuse_next(bridge, now);
	}

	return bridge->served;
}

bool ocre_bridge_handle(struct ocre_bridge *bridge, const struct pollfd pfds[OCRE_BRIDGE_PFDS], int64_t now)
{
	struct ocre_ipc_channel *channel = &bridge->channel;
	const size_t old_len = channel->out_len;

	if (bridge->state == LEAVING) {
		return wait_for_files(bridge, pfds + 1, now);
	}

	const int rc = ocre_ipc_channel_handle(channel, pfds);

	if (bridge->state == CHECKING && (rc || channel->tls_status == OCRE_PLATFORM_TLS_READY)) {
		if (bridge->ops->checked) {
			bridge->ops->checked(bridge->ops->arg, channel->tls_status);
		}

		bridge->state = RECEIVING;
		bridge->deadline = now + CLIENT_TIMEOUT_MS;

		if (channel->tls_status == OCRE_PLATFORM_TLS_NO_TLS) {
			/* It can read this, and it is not a secret */

			ocre_platform_tls_close(channel->tls);
			channel->tls = NULL;
			channel->tls_status = OCRE_PLATFORM_TLS_READY;
			refuse_with(bridge, OCRE_IPC_ERROR_FAILED, "The daemon needs a key", now);
			return true;
		}
	}

	if (rc && channel->tls &&
	    (bridge->state == ANSWERING || bridge->state == FINISHED || bridge->idle_since != INT64_MAX)) {
		/* The client has closed the encryption, but the end of the connection itself comes after that. Wait for
		 * it, or we would still be the first one.
		 */

		ocre_platform_tls_close(channel->tls);
		channel->tls = NULL;
		channel->out_len = 0;
		ocre_ipc_channel_start(channel, NULL, false);
		close_fd(&bridge->local);
		bridge->idle_since = INT64_MAX;
		bridge->state = FINISHED;
		bridge->deadline = now + FINISH_TIMEOUT_MS;
		return true;
	}

	if (rc) {
		return bridge->state == WAITING && leave(bridge, now);
	}

	if (bridge->state == FINISHED && now >= bridge->deadline) {
		/* If it was closed completely now, the client could lose what it did not read yet */

		ocre_ipc_channel_shutdown(channel);
		bridge->state = CLOSING;
		bridge->deadline = now + CLOSE_TIMEOUT_MS;
		return true;
	}

	if (bridge->state == CHECKING && now >= bridge->deadline && bridge->ops->checked) {
		bridge->ops->checked(bridge->ops->arg, channel->tls_status);
	}

	if (bridge->state != WAITING && now >= bridge->deadline) {
		return false;
	}

	if (bridge->state == RECEIVING && pfds[OCRE_IPC_CHANNEL_PFDS].revents) {
		close_fd(&bridge->local);
		refuse_next(bridge, now);
	} else if (bridge->state == RECEIVING && channel->has_message) {
		handle_request(bridge, now);
	}

	if (channel->read_little) {
		channel->collecting = true;
		bridge->collect_until = 0;
	} else if (now >= bridge->collect_until) {
		channel->collecting = false;
	}

	/* Everything that the container has written is already in the files when the answer comes */

	if (bridge->state == WAITING && (pfds[OCRE_IPC_CHANNEL_PFDS].revents || channel->draining) &&
	    ocre_ipc_channel_drain(channel)) {
		start_answering(bridge, true, now);
	}

	if (bridge->state == ANSWERING) {
		if (channel->out_len < old_len) {
			bridge->deadline = now + CLIENT_TIMEOUT_MS;
		}

		if (!channel->out_len && !copy_answer(bridge)) {
			finish_answer(bridge, now);
		}
	}

	if (bridge->state == RECEIVING && bridge->served) {
		check_idle(bridge, now);
	}

	return true;
}
