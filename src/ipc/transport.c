/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/peer.h>

#define RECEIVE_SIZE 4096

/* The other end was closed. It depends on the caller if this is an error. */
static bool is_disconnected(int error)
{
	return error == ECONNRESET || error == EPIPE;
}

/* Wait until there is something to receive. Fails if the client is gone before this, or if something else ends it */
static int wait_for_answer(int socket, int client, struct ocre_ipc_wait *wait, struct ocre_error *error)
{
	const sigset_t *mask = wait ? wait->mask : NULL;
	struct pollfd pfds[] = {
		{.fd = socket, .events = POLLIN},
		{.fd = client},
		{.fd = wait ? wait->cancel_fd : -1, .events = POLLIN},
	};

	for (;;) {
		int rc = ocre_platform_wait(pfds, sizeof(pfds) / sizeof(pfds[0]), mask);
		if (rc < 0 && errno == EINTR && mask) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Interrupted by a signal");
			return -1;
		}

		if (rc < 0 && errno != EINTR) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for the answer: %s", strerror(errno));
			return -1;
		}

		if (rc > 0 && pfds[0].revents) {
			return 0;
		}

		if (rc > 0) {
			if (pfds[2].revents) {
				wait->cancelled = true;
			} else {
				ocre_error_set(error, OCRE_ERROR_FAILED, "The client does not wait anymore");
			}

			return -1;
		}
	}
}

/* With a mask, one of its signals also ends this if the rest of the answer does not come. The connection can only be
 * used again if it was the last thing that has come.
 */
static int receive_answer(int socket, const sigset_t *mask, struct ocre_ipc_message *answer, bool *again,
			  struct ocre_error *error)
{
	struct ocre_ipc_wait rest = {.mask = mask, .cancel_fd = -1};
	int ret = -1;
	char *data = NULL;
	size_t size = 0;
	size_t len = 0;
	size_t end;

	while (!(end = ocre_ipc_find_end(data, len))) {
		if (len == size) {
			size = size ? 2 * size : RECEIVE_SIZE;

			char *new_data = realloc(data, size);
			if (!new_data) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
				goto finish;
			}

			data = new_data;
		}

		if (mask && wait_for_answer(socket, -1, &rest, error)) {
			goto finish;
		}

		ssize_t n = recv(socket, data + len, size - len, 0);
		if (n < 0 && errno == EINTR) {
			continue;
		}

		if (n == 0 || (n < 0 && is_disconnected(errno))) {
			ret = 1;
			goto finish;
		}

		if (n < 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to receive the answer: %s", strerror(errno));
			goto finish;
		}

		len += n;
	}

	if (ocre_ipc_decode(data, end, true, answer)) {
		const char *reason = ocre_ipc_get(answer, "message");

		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: %s", reason ? reason : "not enough memory");
		ocre_ipc_clear(answer);
		goto finish;
	}

	*again = len == end && !ocre_ipc_is_last(answer->error);
	ret = 0;

finish:
	free(data);

	return ret;
}

/* On success, this also tells if the connection can be used again */
static int exchange(int socket, const struct ocre_ipc_message *request, const int *fds, int client,
		    struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, bool *again, struct ocre_error *error)
{
	int ret = -1;
	char *data = NULL;
	size_t len = 0;

	*answer = (struct ocre_ipc_message){0};

	const enum ocre_ipc_error rc = ocre_ipc_encode(request, false, &data, &len);
	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to send the request: %s",
			       rc == OCRE_IPC_ERROR_TOO_LARGE ? "it is too large" : "not enough memory");
		return -1;
	}

	/* If the other end has closed the connection without reading everything, its answer tells why */

	if (ocre_platform_local_send(socket, data, len, fds, fds ? OCRE_IPC_STDIO_COUNT : 0) &&
	    !is_disconnected(errno)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to send the request: %s", strerror(errno));
		goto finish;
	}

	if ((client >= 0 || wait) && wait_for_answer(socket, client, wait, error)) {
		goto finish;
	}

	ret = receive_answer(socket, wait ? wait->mask : NULL, answer, again, error);

finish:
	free(data);

	return ret;
}

int ocre_ipc_exchange(int socket, const struct ocre_ipc_message *request, const int *fds, int client,
		      const sigset_t *mask, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	bool again;
	struct ocre_ipc_wait wait = {.mask = mask, .cancel_fd = -1};

	*answer = (struct ocre_ipc_message){0};

	if (ocre_platform_check_peer(socket, NULL, error)) {
		return -1;
	}

	return exchange(socket, request, fds, client, mask ? &wait : NULL, answer, &again, error);
}

static int connect_daemon(const char *path, struct ocre_error *error)
{
	int s = ocre_platform_local_connect(path);
	if (s < 0) {
		const int saved_errno = errno;
		const bool missing = saved_errno == ENOENT || saved_errno == ECONNREFUSED;
		char *users = saved_errno == EACCES ? ocre_platform_explain_access(path) : NULL;
		const char *hint = missing ? "Is it running?" : users;

		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to connect to the daemon at '%s': %s%s%s", path,
			       strerror(saved_errno), hint ? ". " : "", hint ? hint : "");
		free(users);
		return -1;
	}

	/* This is the one of the packages, or the one in /tmp of a build from the source */

	const bool is_default = !strcmp(path, OCRE_IPC_DEFAULT_SOCKET_PATH);

	if (ocre_platform_check_peer(s, is_default ? path : NULL, error)) {
		close(s);
		return -1;
	}

	return s;
}

/* If we do not wait for the answer anymore, the daemon has to know it, also if another process has a copy of the socket
 */
static void end_connection(int socket)
{
	shutdown(socket, SHUT_RDWR);
	close(socket);
}

/* Between two requests, the daemon only sends something if it does not want another one */
static bool was_closed(int socket)
{
	struct pollfd pfd = {.fd = socket, .events = POLLIN};

	return poll(&pfd, 1, 0) != 0;
}

int ocre_ipc_call(const char *path, int *idle, const struct ocre_ipc_message *request, const int *fds,
		  struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int s = idle ? *idle : -1;

	*answer = (struct ocre_ipc_message){0};

	if (idle) {
		*idle = -1;
	}

	if (s >= 0 && was_closed(s)) {
		end_connection(s);
		s = -1;
	}

	for (int tries = 1;; tries++) {
		bool again = false;

		if (s < 0 && (s = connect_daemon(path, error)) < 0) {
			return -1;
		}

		int rc = exchange(s, request, fds, -1, wait, answer, &again, error);

		if (!rc && again && idle) {
			*idle = s;
			return 0;
		}

		end_connection(s);
		s = -1;

		if (!rc && answer->error == OCRE_IPC_ERROR_CLOSING) {
			/* Nobody has read the request. If the daemon ends, there is no other connection. But a busy one
			 * can also do this with a new one, if it has no more files.
			 */

			ocre_ipc_clear(answer);

			if (tries < OCRE_IPC_MAX_TRIES) {
				continue;
			}

			rc = 1;
		}

		if (rc > 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The connection was closed before the answer");
			rc = -1;
		}

		return rc;
	}
}
