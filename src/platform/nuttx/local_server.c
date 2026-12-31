/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What only the server of the monolithic mode needs, for its socket and for the terminals of its clients. The daemon on
 * Linux has more to check, so it does this itself.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>
#include <ocre/platform/terminal.h>

#define LISTEN_BACKLOG 4

bool ocre_platform_local_is_read(int s)
{
	int left = 0;

	return !ioctl(s, FIONWRITE, &left) && !left;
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

bool ocre_platform_is_terminal(int fd)
{
	struct termios terminal;

	return !tcgetattr(fd, &terminal);
}

ssize_t ocre_platform_read_available(int fd, void *data, size_t size)
{
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	/* The terminal also belongs to other programs, so do not change its flags */

	if (poll(&pfd, 1, 0) <= 0) {
		errno = EAGAIN;
		return -1;
	}

	/* If the connection was closed, there is nothing to read */

	return (pfd.revents & POLLIN) ? read(fd, data, size) : 0;
}
