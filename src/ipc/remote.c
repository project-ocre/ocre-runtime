/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ipc/channel.h>
#include <ocre/ipc/key.h>
#include <ocre/ipc/remote.h>
#include <ocre/ipc/tcp.h>

/* The largest list. A daemon that sends more is not one of ours, and we would need all the memory for it. */
#define ANSWER_MAX	       (16 * 1024 * 1024)

#define CONNECT_TIMEOUT_MS     10000

/* While we are in the background, look so often if this has changed */
#define BACKGROUND_INTERVAL_MS 500

/* It has the buffers, so it is large for the stack of a thread */
struct ocre_ipc_remote {
	int socket;
	struct ocre_ipc_channel channel;
};

struct call {
	const struct ocre_ipc_address *address;
	struct ocre_ipc_wait *wait;
	struct ocre_error *error;
	struct ocre_ipc_channel *channel;

	/* The request, and how much of it was sent */
	char *data;
	size_t len;
	size_t sent;

	bool accepted; /* From now on, the input can be used */
};

static int64_t get_time(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Wait until the connection is there. Returns an error number, or -1 if something else has ended the wait. */
static int wait_for_connection(int socket, struct ocre_ipc_wait *wait)
{
	int error = 0;
	socklen_t len = sizeof(error);
	const int64_t deadline = get_time() + CONNECT_TIMEOUT_MS;

	for (;;) {
		struct pollfd pfds[] = {
			{.fd = socket, .events = POLLOUT},
			{.fd = wait ? wait->cancel_fd : -1, .events = POLLIN},
		};
		const int64_t left = deadline - get_time();

		if (left <= 0) {
			return ETIMEDOUT;
		}

		const struct timespec timeout = {.tv_sec = left / 1000, .tv_nsec = left % 1000 * 1000000};
		const int rc = ppoll(pfds, 2, &timeout, wait ? wait->mask : NULL);

		if (rc < 0 && (errno != EINTR || (wait && wait->mask))) {
			return errno;
		}

		if (rc > 0 && wait && pfds[1].revents) {
			wait->cancelled = true;
			return -1;
		}

		if (rc > 0) {
			return getsockopt(socket, SOL_SOCKET, SO_ERROR, &error, &len) ? errno : error;
		}
	}
}

static int connect_daemon(const struct ocre_ipc_address *address, struct ocre_ipc_wait *wait, struct ocre_error *error)
{
	int s = -1;
	int reason = 0;

	struct addrinfo *list = ocre_ipc_address_resolve(address, 0, error);
	if (!list) {
		return -1;
	}

	/* A name can have several addresses, for example one for IPv6 that does not work here */

	for (const struct addrinfo *info = list; info && s < 0 && reason >= 0; info = info->ai_next) {
		s = socket(info->ai_family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		reason = s < 0 || connect(s, info->ai_addr, info->ai_addrlen) ? errno : 0;

		if (s >= 0 && reason == EINPROGRESS) {
			reason = wait_for_connection(s, wait);
		}

		if (s >= 0 && reason) {
			close(s);
			s = -1;
		}
	}

	freeaddrinfo(list);

	if (s >= 0) {
		ocre_ipc_tcp_prepare(s);
	} else if (reason == EINTR) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Interrupted by a signal");
	} else if (reason > 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to connect to the daemon at 'tcp://%s:%s': %s%s",
			       address->host, address->port, strerror(reason),
			       reason == ECONNREFUSED ? ". Is it running?" : "");
	}

	return s;
}

/* The terminal is not for us now. If we read it, the system would stop us. */
static bool is_background_terminal(int fd)
{
	const pid_t foreground = fd >= 0 && isatty(fd) ? tcgetpgrp(fd) : -1;

	return foreground >= 0 && foreground != getpgrp();
}

/* Somebody has closed our output, for example "head". We continue without it, and tell it to the daemon. */
static void discard_sigpipe(void)
{
	sigset_t signals;
	const struct timespec now = {0};

	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);

	while (sigtimedwait(&signals, NULL, &now) < 0 && errno == EINTR) {
	}
}

static int fail(const struct call *call)
{
	const char *host = call->address->host;
	const char *port = call->address->port;
	const char *reason = call->channel->error == EPROTO ? "The daemon has sent something that is not valid"
			     : call->channel->error	    ? strerror(call->channel->error)
							    : "It was closed before the answer";

	if (call->channel->tls_status == OCRE_PLATFORM_TLS_REFUSED) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "The daemon at 'tcp://%s:%s' has another key", host,
			       port);
	} else if (call->channel->tls_status == OCRE_PLATFORM_TLS_NO_TLS) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "The daemon at 'tcp://%s:%s' does not use a key", host,
			       port);
	} else if (call->channel->tls_status == OCRE_PLATFORM_TLS_READY) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Lost the connection to 'tcp://%s:%s': %s", host, port,
			       reason);
	} else {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Failed to use the key with 'tcp://%s:%s'", host, port);
	}

	return -1;
}

/* Copy everything until there is a message, and until what came before it is written */
static int wait_for_message(struct call *call)
{
	struct ocre_ipc_channel *channel = call->channel;
	const sigset_t *mask = call->wait ? call->wait->mask : NULL;
	bool first = true;

	while (!channel->has_message || !ocre_ipc_channel_is_written(channel)) {
		struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS + 1];
		const struct timespec none = {0};
		const struct timespec interval = {.tv_nsec = BACKGROUND_INTERVAL_MS * 1000000};

		call->sent += ocre_ipc_channel_send(channel, call->data + call->sent, call->len - call->sent);
		ocre_ipc_channel_get_events(channel, pfds);
		pfds[OCRE_IPC_CHANNEL_PFDS] =
			(struct pollfd){.fd = call->wait ? call->wait->cancel_fd : -1, .events = POLLIN};

		const bool background = is_background_terminal(pfds[1].fd);

		if (background) {
			pfds[1].fd = -1;
		}

		/* The first time, there can be something that came together with the last message */

		const int rc = ppoll(pfds, OCRE_IPC_CHANNEL_PFDS + 1,
				     first	  ? &none
				     : background ? &interval
						  : NULL,
				     mask);

		first = false;

		if (rc < 0 && errno == EINTR && !mask) {
			continue;
		}

		if (rc < 0) {
			if (errno == EINTR) {
				ocre_error_set(call->error, OCRE_ERROR_FAILED, "Interrupted by a signal");
			} else {
				ocre_error_set(call->error, OCRE_ERROR_FAILED, "Failed to wait for the answer: %s",
					       strerror(errno));
			}

			return -1;
		}

		if (call->wait && pfds[OCRE_IPC_CHANNEL_PFDS].revents) {
			call->wait->cancelled = true;
			return -1;
		}

		const int failed = ocre_ipc_channel_handle(channel, pfds);

		discard_sigpipe();

		if (failed) {
			return fail(call);
		}
	}

	return 0;
}

static int decode_answer(const struct call *call, struct ocre_ipc_message *answer)
{
	if (ocre_ipc_decode(call->channel->message, call->channel->message_len, true, answer)) {
		const char *reason = ocre_ipc_get(answer, "message");

		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Invalid answer: %s",
			       reason ? reason : "not enough memory");
		ocre_ipc_clear(answer);
		return -1;
	}

	return 0;
}

/* Get what to send. The daemon has to know what our files are, because it cannot look at them. */
static int encode_request(struct call *call, const struct ocre_ipc_message *request, const int *fds)
{
	const char *field = NULL;
	struct ocre_ipc_message copy = {.request = request->request};
	const bool shows_output = request->request == OCRE_IPC_START;
	const bool shows_messages = shows_output || request->request == OCRE_IPC_PULL || ocre_ipc_get(request, "url");

	while ((field = ocre_ipc_next(request, field))) {
		char name[32] = {0};
		const char *value = strchr(field, '=') + 1;

		/* All the names in the table are shorter. Other ones are refused anyway. */

		strncpy(name, field, sizeof(name) - 1);
		name[strcspn(name, "=")] = '\0';
		ocre_ipc_add(&copy, name, value);
	}

	if (fds) {
		ocre_ipc_add(&copy, "streams", "inside");
		ocre_ipc_add(&copy, "terminal_stdout", shows_output && isatty(fds[1]) ? "1" : NULL);
		ocre_ipc_add(&copy, "terminal_stderr", shows_messages && isatty(fds[2]) ? "1" : NULL);
	}

	const enum ocre_ipc_error rc = ocre_ipc_encode(&copy, false, &call->data, &call->len);

	ocre_ipc_clear(&copy);

	if (rc) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Failed to send the request: %s",
			       rc == OCRE_IPC_ERROR_TOO_LARGE ? "it is too large" : "not enough memory");
	}

	return rc ? -1 : 0;
}

static int exchange(struct call *call, const struct ocre_ipc_message *request, const int *fds,
		    struct ocre_ipc_message *answer)
{
	/* Only these have an input. The others give any file for it. */

	const bool has_input = request->request == OCRE_IPC_START || request->request == OCRE_IPC_ATTACH ||
			       (request->request == OCRE_IPC_LOAD && !ocre_ipc_get(request, "url"));

	if (encode_request(call, request, fds) || wait_for_message(call) || decode_answer(call, answer)) {
		return -1;
	}

	if (!fds) {
		return 0;
	}

	if (answer->error == OCRE_IPC_ERROR_UNKNOWN_FIELD) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED,
			       "The daemon at 'tcp://%s:%s' cannot do this over the network, or it is too old",
			       call->address->host, call->address->port);
		return -1;
	}

	if (answer->error) {
		return 0;
	}

	/* The request was accepted. Now the streams come, and then the actual answer. */

	call->accepted = true;

	const int files[OCRE_IPC_STDIO_COUNT] = {has_input ? fds[0] : -1, fds[1], fds[2]};

	ocre_ipc_clear(answer);

	if (ocre_ipc_channel_start(call->channel, files, true)) {
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	const int rc = wait_for_message(call) || decode_answer(call, answer) ? -1 : 0;
	const int reason = call->channel->write_error;

	/* Without this, a file on a full disk looks complete. The daemon only knows that we do not take more. For the
	 * others, the output is not the result of the command.
	 */

	if (reason && (request->request == OCRE_IPC_SAVE || request->request == OCRE_IPC_LOGS)) {
		ocre_error_clear(call->error);
		ocre_error_set(call->error, OCRE_ERROR_FAILED, "Failed to write the output: %s", strerror(reason));
		return -1;
	}

	return rc;
}

/* Prepare the encryption with the only key in the file */
static struct ocre_platform_tls *open_tls(int socket, const char *key_file, struct ocre_error *error)
{
	struct ocre_platform_tls_key key;
	struct ocre_platform_tls *tls = NULL;

	if (!ocre_ipc_key_read(key_file, NULL, &key, error)) {
		tls = ocre_platform_tls_open(socket, &key, NULL, NULL);

		if (!tls) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to prepare the encryption");
		}
	}

	ocre_ipc_key_clear(&key);

	return tls;
}

static struct ocre_ipc_remote *open_remote(const struct ocre_ipc_address *address, const char *key_file,
					   struct ocre_ipc_wait *wait, struct ocre_error *error)
{
	struct ocre_platform_tls *tls = NULL;
	struct ocre_ipc_remote *remote = calloc(1, sizeof(struct ocre_ipc_remote));

	if (!remote) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	remote->socket = connect_daemon(address, wait, error);

	if (remote->socket < 0 || (key_file && !(tls = open_tls(remote->socket, key_file, error)))) {
		if (remote->socket >= 0) {
			close(remote->socket);
		}

		free(remote);
		return NULL;
	}

	ocre_ipc_channel_open(&remote->channel, remote->socket, tls, ANSWER_MAX);

	return remote;
}

/* The caller has blocked SIGPIPE */
static void close_remote(struct ocre_ipc_remote *remote, bool is_ours)
{
	if (is_ours) {
		ocre_ipc_channel_shutdown(&remote->channel);
	}

	ocre_ipc_channel_close(&remote->channel);
	close(remote->socket);
	free(remote);
}

/* Between two requests, the daemon only sends something if it does not want another one. This can also have come
 * together with the last answer.
 */
static bool was_closed(const struct ocre_ipc_remote *remote)
{
	struct pollfd pfd = {.fd = remote->socket, .events = POLLIN};
	const struct ocre_ipc_channel *channel = &remote->channel;

	return channel->in_len || (channel->tls && ocre_platform_tls_has_data(channel->tls)) || poll(&pfd, 1, 0) != 0;
}

/* Send a request on this connection. Returns true if the connection can be used again. */
static bool use_remote(struct ocre_ipc_remote *remote, struct call *call, const struct ocre_ipc_message *request,
		       const int *fds, struct ocre_ipc_message *answer, int *rc)
{
	call->channel = &remote->channel;
	call->sent = 0;
	call->accepted = false;
	*rc = exchange(call, request, fds, answer);
	free(call->data);
	call->data = NULL;

	/* If a part of the input was not sent, the next request would be behind it, and nobody needs it anymore */

	if (*rc || ocre_ipc_is_last(answer->error) || remote->channel.out_len) {
		return false;
	}

	ocre_ipc_channel_finish(&remote->channel);

	return true;
}

int ocre_ipc_remote_call(const struct ocre_ipc_address *address, const char *key_file, struct ocre_ipc_remote **idle,
			 const struct ocre_ipc_message *request, const int *fds, struct ocre_ipc_wait *wait,
			 struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int rc = -1;
	int tries = 0;
	bool again = true;
	sigset_t signals, old_signals;
	struct ocre_ipc_remote *remote = *idle;
	struct call call = {.address = address, .wait = wait, .error = error};

	*idle = NULL;
	*answer = (struct ocre_ipc_message){0};

	if (ocre_ipc_get(request, "direct_stdin") || ocre_ipc_get(request, "direct_stdout") ||
	    ocre_ipc_get(request, "direct_stderr")) {
		*idle = remote;
		ocre_error_set(error, OCRE_ERROR_FAILED, "A container cannot use the files of a remote client itself");
		return -1;
	}

	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, &old_signals);

	if (remote && was_closed(remote)) {
		close_remote(remote, true);
		remote = NULL;
	}

	while (again) {
		again = false;

		if (!remote && !(remote = open_remote(address, key_file, wait, error))) {
			break;
		}

		if (use_remote(remote, &call, request, fds, answer, &rc)) {
			*idle = remote;
			break;
		}

		close_remote(remote, true);
		remote = NULL;

		if (!rc && answer->error == OCRE_IPC_ERROR_CLOSING) {
			/* Nobody has read the request. But after it was accepted, a part of the input can be lost. */

			ocre_ipc_clear(answer);
			again = !call.accepted && ++tries < OCRE_IPC_MAX_TRIES;
			rc = -1;

			if (!again) {
				ocre_error_set(error, OCRE_ERROR_FAILED,
					       "Lost the connection to 'tcp://%s:%s': It was closed before the answer",
					       address->host, address->port);
			}
		}
	}

	discard_sigpipe();
	pthread_sigmask(SIG_SETMASK, &old_signals, NULL);

	return rc;
}

void ocre_ipc_remote_close(struct ocre_ipc_remote *remote, bool is_ours)
{
	sigset_t signals, old_signals;

	if (!remote) {
		return;
	}

	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, &old_signals);

	close_remote(remote, is_ours);

	discard_sigpipe();
	pthread_sigmask(SIG_SETMASK, &old_signals, NULL);
}
