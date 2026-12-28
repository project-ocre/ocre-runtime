/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>

#define LISTEN_BACKLOG 4

/* Properly aligned buffer for the control message */
union control {
	struct cmsghdr header;
	char buffer[CMSG_SPACE(sizeof(int) * OCRE_PLATFORM_LOCAL_FILES)];
};

int ocre_platform_local_address(const char *path, struct sockaddr_un *address)
{
	memset(address, 0, sizeof(*address));
	address->sun_family = AF_UNIX;

	if (!path || path[0] == '\0' || strlen(path) >= sizeof(address->sun_path)) {
		return -1;
	}

	strcpy(address->sun_path, path);

	return 0;
}

int ocre_platform_local_connect(const char *path)
{
	struct sockaddr_un address;

	if (ocre_platform_local_address(path, &address)) {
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

int ocre_platform_local_send(int s, const void *data, size_t len, const int *fds, size_t fd_count)
{
	union control control;
	const char *next = data;

	if (fd_count > OCRE_PLATFORM_LOCAL_FILES) {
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

		ssize_t n = sendmsg(s, &msg, MSG_NOSIGNAL);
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

ssize_t ocre_platform_local_receive(int s, void *buffer, size_t size, int *fds, size_t *fd_count)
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
		n = recvmsg(s, &msg, MSG_CMSG_CLOEXEC);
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

			if (*fd_count < OCRE_PLATFORM_LOCAL_FILES) {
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

int ocre_platform_local_listen(const char *path)
{
	struct sockaddr_un address;

	if (ocre_platform_local_address(path, &address)) {
		errno = ENAMETOOLONG;
		return -1;
	}

	const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0) {
		return -1;
	}

	if (bind(s, (const struct sockaddr *)&address, sizeof(address)) || listen(s, LISTEN_BACKLOG)) {
		const int saved_errno = errno;

		close(s);
		errno = saved_errno;
		return -1;
	}

	return s;
}

int ocre_platform_local_accept(int listener)
{
	return accept4(listener, NULL, NULL, SOCK_CLOEXEC);
}

void ocre_platform_local_discard(int fd)
{
	const int null_fd = ocre_platform_open_null();

	if (null_fd >= 0) {
		dup2(null_fd, fd);
		close(null_fd);
	}
}

int ocre_platform_wait(struct pollfd *pfds, size_t count, const sigset_t *mask)
{
	return ppoll(pfds, count, NULL, mask);
}

int ocre_platform_open_null(void)
{
	return open("/dev/null", O_RDWR | O_CLOEXEC);
}
