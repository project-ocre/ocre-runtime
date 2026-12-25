/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>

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

int ocre_ipc_send(int socket, const uint8_t *data, size_t len, const int *fds, size_t fd_count)
{
	union control control;

	if (fd_count > OCRE_IPC_STDIO_COUNT) {
		errno = EINVAL;
		return -1;
	}

	while (len) {
		struct iovec iov = {
			.iov_base = (void *)data,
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

		data += n;
		len -= n;
		fd_count = 0;
	}

	return 0;
}

ssize_t ocre_ipc_receive(int socket, uint8_t *buffer, size_t size, int *fds, size_t *fd_count)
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

static int receive_response(int socket, struct ocre_ipc_response *response)
{
	int ret = -1;
	size_t received = 0;
	size_t offset = 0;
	size_t len = 0;

	uint8_t *buffer = malloc(OCRE_IPC_FRAME_MAX);
	if (!buffer) {
		fprintf(stderr, "Failed to allocate memory for the response\n");
		return -1;
	}

	int complete;
	while ((complete = ocre_ipc_frame_decode(buffer, received, &offset, &len)) == 0) {
		ssize_t n = recv(socket, buffer + received, OCRE_IPC_FRAME_MAX - received, 0);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			if (is_disconnected(errno)) {
				ret = 1;
				goto finish;
			}
			fprintf(stderr, "Failed to receive the response: %s\n", strerror(errno));
			goto finish;
		}

		if (n == 0) {
			ret = 1;
			goto finish;
		}

		received += n;
	}

	enum ocre_ipc_error error = OCRE_IPC_ERROR_MALFORMED;

	if (complete > 0) {
		error = ocre_ipc_response_decode(buffer + offset, len, response);
	}

	if (error) {
		fprintf(stderr, "Invalid response: %s\n", ocre_ipc_strerror(error));
		goto finish;
	}

	ret = 0;

finish:
	free(buffer);

	return ret;
}

/* Get the information about the directory of a file */
static int stat_directory(const char *path, struct stat *st)
{
	struct sockaddr_un address;

	/* The path fits here, and it is not the only thing in it */

	if (ocre_ipc_address(path, &address)) {
		return -1;
	}

	char *slash = strrchr(address.sun_path, '/');
	if (!slash) {
		return stat(".", st);
	}

	slash[slash == address.sun_path ? 1 : 0] = '\0';

	return stat(address.sun_path, st);
}

/* The daemon of the system has its own user. Its socket is the default one of the packages, /run/ocre/ocre.sock. Only
 * root can create a directory in /run, so root has decided who owns this one, and nobody else can create files in it.
 *
 * This is not true for any other path, and also not for the default one of a build from the source, which is in /tmp.
 */
static bool is_user_of_system_daemon(const char *path, uid_t user)
{
	struct stat st;

	return path && !strcmp(path, OCRE_IPC_DEFAULT_SOCKET_PATH) && !stat_directory(path, &st) && st.st_uid == user &&
	       !(st.st_mode & S_IWOTH);
}

/* Any user can create a socket, for example in /tmp. Whoever listens there gets our files. So only trust our own user,
 * root, and the daemon of the system.
 */
static int check_peer_user(int s, const char *path)
{
	struct ucred peer;
	socklen_t len = sizeof(peer);

	if (getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len)) {
		fprintf(stderr, "Failed to get the user of the control socket: %s\n", strerror(errno));
		return -1;
	}

	if (peer.uid != 0 && peer.uid != geteuid() && !is_user_of_system_daemon(path, peer.uid)) {
		fprintf(stderr, "The control socket belongs to another user (%ld)\n", (long)peer.uid);
		return -1;
	}

	return 0;
}

/* Wait until there is something to receive. Fails if the client is gone before this. */
static int wait_for_response(int socket, int client)
{
	struct pollfd pfds[] = {{.fd = socket, .events = POLLIN}, {.fd = client}};

	for (;;) {
		int rc = poll(pfds, 2, -1);
		if (rc < 0 && errno != EINTR) {
			perror("poll");
			return -1;
		}

		if (rc > 0) {
			return pfds[0].revents ? 0 : -1;
		}
	}
}

/* The path is where the socket is connected to, or NULL */
static int exchange(int socket, const char *path, const struct ocre_ipc_request *request, const int *fds,
		    size_t fd_count, int client, struct ocre_ipc_response *response)
{
	int ret = -1;
	uint8_t *frame = NULL;
	size_t len = 0;

	memset(response, 0, sizeof(*response));

	enum ocre_ipc_error error = ocre_ipc_request_encode(request, &frame, &len);
	if (error) {
		fprintf(stderr, "Failed to encode the request: %s\n", ocre_ipc_strerror(error));
		return -1;
	}

	if (check_peer_user(socket, path)) {
		goto finish;
	}

	if (ocre_ipc_send(socket, frame, len, fds, fd_count)) {
		if (is_disconnected(errno)) {
			ret = 1;
			goto finish;
		}
		fprintf(stderr, "Failed to send the request: %s\n", strerror(errno));
		goto finish;
	}

	if (client >= 0 && wait_for_response(socket, client)) {
		goto finish;
	}

	ret = receive_response(socket, response);

finish:
	free(frame);

	return ret;
}

int ocre_ipc_exchange(int socket, const struct ocre_ipc_request *request, const int *fds, size_t fd_count, int client,
		      struct ocre_ipc_response *response)
{
	return exchange(socket, NULL, request, fds, fd_count, client, response);
}

/* Tell the user who can use the socket. Without access to its directory, only the directory is known. */
static void explain_permissions(const char *path)
{
	struct stat st;
	mode_t group_bit = S_IWGRP;
	char buffer[4096];
	struct group group_entry;
	struct group *group = NULL;
	struct passwd user_entry;
	struct passwd *user = NULL;

	if (stat(path, &st)) {
		group_bit = S_IXGRP;

		if (stat_directory(path, &st)) {
			return;
		}
	}

	if ((st.st_mode & group_bit) && st.st_gid != 0 &&
	    !getgrgid_r(st.st_gid, &group_entry, buffer, sizeof(buffer), &group) && group) {
		fprintf(stderr,
			"Only the members of the group '%s' can use it. To join it, run this command and log in "
			"again:\n  sudo usermod -aG %s \"$USER\"\n",
			group->gr_name, group->gr_name);
	} else if (!getpwuid_r(st.st_uid, &user_entry, buffer, sizeof(buffer), &user) && user) {
		fprintf(stderr, "Only the user '%s' can use it\n", user->pw_name);
	}
}

int ocre_ipc_call(const char *path, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		  struct ocre_ipc_response *response)
{
	memset(response, 0, sizeof(*response));

	int s = ocre_ipc_connect(path);
	if (s < 0) {
		const int error = errno;

		fprintf(stderr, "Failed to connect to the daemon at '%s': %s\n", path, strerror(error));

		if (error == EACCES) {
			explain_permissions(path);
		}

		return -1;
	}

	int rc = exchange(s, path, request, fds, fd_count, -1, response);
	if (rc > 0) {
		fprintf(stderr, "The connection was closed before the response\n");
		rc = -1;
	}

	close(s);

	return rc;
}
