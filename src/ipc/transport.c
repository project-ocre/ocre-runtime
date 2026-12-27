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
#include <ocre/platform/peer.h>

#define RECEIVE_SIZE 4096

/* Properly aligned buffer for the control message */
union control {
	struct cmsghdr header;
	char buffer[CMSG_SPACE(sizeof(int) * OCRE_IPC_STDIO_COUNT)];
};

int ocre_ipc_address(const char *path, struct sockaddr_un *address)
{
	memset(address, 0, sizeof(*address));
	address->sun_family = AF_UNIX;

	if (!path || path[0] == '\0' || strlen(path) >= sizeof(address->sun_path)) {
		return -1;
	}

	strcpy(address->sun_path, path);

	return 0;
}

int ocre_ipc_connect(const char *path)
{
	struct sockaddr_un address;

	if (ocre_ipc_address(path, &address)) {
		errno = ENAMETOOLONG;
		return -1;
	}

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0) {
		return -1;
	}

	if (connect(s, (struct sockaddr *)&address, sizeof(address))) {
		int saved_errno = errno;
		close(s);
		errno = saved_errno;
		return -1;
	}

	return s;
}

int ocre_ipc_send(int socket, const void *data, size_t len, const int *fds, size_t fd_count)
{
	union control control;
	const char *next = data;

	if (fd_count > OCRE_IPC_STDIO_COUNT) {
		errno = EINVAL;
		return -1;
	}

	while (len) {
		struct iovec iov = {
			.iov_base = (void *)next,
			.iov_len = len,
		};

		struct msghdr msg = {
			.msg_iov = &iov,
			.msg_iovlen = 1,
		};

		if (fd_count) {
			memset(&control, 0, sizeof(control));
			msg.msg_control = control.buffer;
			msg.msg_controllen = CMSG_SPACE(sizeof(int) * fd_count);

			struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
			cmsg->cmsg_level = SOL_SOCKET;
			cmsg->cmsg_type = SCM_RIGHTS;
			cmsg->cmsg_len = CMSG_LEN(sizeof(int) * fd_count);
			memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * fd_count);
		}

		ssize_t n = sendmsg(socket, &msg, MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}

		next += n;
		len -= n;
		fd_count = 0;
	}

	return 0;
}

ssize_t ocre_ipc_receive(int socket, void *buffer, size_t size, int *fds, size_t *fd_count)
{
	union control control;

	struct iovec iov = {
		.iov_base = buffer,
		.iov_len = size,
	};

	struct msghdr msg = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.buffer,
		.msg_controllen = sizeof(control.buffer),
	};

	ssize_t n;
	do {
		n = recvmsg(socket, &msg, MSG_CMSG_CLOEXEC);
	} while (n < 0 && errno == EINTR);

	if (n < 0) {
		return n;
	}

	/* The kernel closes the ones that do not fit in the control buffer */

	bool too_many = msg.msg_flags & MSG_CTRUNC;

	for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg); cmsg; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
		if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) {
			continue;
		}

		size_t count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);

		for (size_t i = 0; i < count; i++) {
			int fd;
			memcpy(&fd, CMSG_DATA(cmsg) + i * sizeof(int), sizeof(int));

			if (*fd_count < OCRE_IPC_STDIO_COUNT) {
				fds[(*fd_count)++] = fd;
			} else {
				close(fd);
				too_many = true;
			}
		}
	}

	if (too_many) {
		errno = EPROTO;
		return -1;
	}

	return n;
}

/* The other end was closed. It depends on the caller if this is an error. */
static bool is_disconnected(int error)
{
	return error == ECONNRESET || error == EPIPE;
}

static int receive_answer(int socket, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int ret = -1;
	char *data = NULL;
	size_t size = 0;
	size_t len = 0;

	while (!ocre_ipc_find_end(data, len)) {
		if (len == size) {
			size = size ? 2 * size : RECEIVE_SIZE;

			char *new_data = realloc(data, size);
			if (!new_data) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
				goto finish;
			}

			data = new_data;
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

	if (ocre_ipc_decode(data, len, true, answer)) {
		const char *reason = ocre_ipc_get(answer, "message");

		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: %s", reason ? reason : "not enough memory");
		ocre_ipc_clear(answer);
		goto finish;
	}

	ret = 0;

finish:
	free(data);

	return ret;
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
		int rc = ppoll(pfds, sizeof(pfds) / sizeof(pfds[0]), NULL, mask);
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

/* The path is only set if it is the one of the system. Check ocre_platform_check_peer(). */
static int exchange(int socket, const char *system_path, const struct ocre_ipc_message *request, const int *fds,
		    int client, struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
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

	if (ocre_platform_check_peer(socket, system_path, error)) {
		goto finish;
	}

	/* If the other end has closed the connection without reading everything, its answer tells why */

	if (ocre_ipc_send(socket, data, len, fds, fds ? OCRE_IPC_STDIO_COUNT : 0) && !is_disconnected(errno)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to send the request: %s", strerror(errno));
		goto finish;
	}

	if ((client >= 0 || wait) && wait_for_answer(socket, client, wait, error)) {
		goto finish;
	}

	ret = receive_answer(socket, answer, error);

finish:
	free(data);

	return ret;
}

int ocre_ipc_exchange(int socket, const struct ocre_ipc_message *request, const int *fds, int client,
		      struct ocre_ipc_message *answer, struct ocre_error *error)
{
	return exchange(socket, NULL, request, fds, client, NULL, answer, error);
}

int ocre_ipc_call(const char *path, const struct ocre_ipc_message *request, const int *fds, struct ocre_ipc_wait *wait,
		  struct ocre_ipc_message *answer, struct ocre_error *error)
{
	*answer = (struct ocre_ipc_message){0};

	int s = ocre_ipc_connect(path);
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

	int rc = exchange(s, is_default ? path : NULL, request, fds, -1, wait, answer, error);
	if (rc > 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The connection was closed before the answer");
		rc = -1;
	}

	close(s);

	return rc;
}
