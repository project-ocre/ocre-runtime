/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/types.h>

#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/fdtable.h>

#include <ocre/platform/stream.h>

static ssize_t stream_read(void *obj, void *buf, size_t size)
{
	const struct ocre_platform_stream *stream = obj;

	if (!stream->read) {
		errno = EBADF;
		return -1;
	}

	ssize_t len = stream->read(stream->arg, buf, size);
	if (len == OCRE_PLATFORM_STREAM_END) {
		return 0;
	}

	if (len <= 0) {
		errno = len ? -len : EAGAIN;
		return -1;
	}

	return len;
}

static ssize_t stream_write(void *obj, const void *buf, size_t size)
{
	const struct ocre_platform_stream *stream = obj;

	if (!stream->write) {
		errno = EBADF;
		return -1;
	}

	if (!stream->write(stream->arg, buf, size)) {
		return -1;
	}

	return size;
}

static int stream_close(void *obj)
{
	struct ocre_platform_stream *stream = obj;

	if (stream->close) {
		stream->close(stream->arg);
	}

	free(stream);

	return 0;
}

static int stream_ioctl(void *obj, unsigned int request, va_list args)
{
	switch (request) {
		case ZFD_IOCTL_POLL_PREPARE: {
			const struct zsock_pollfd *pfd = va_arg(args, struct zsock_pollfd *);

			/* It is always possible to write. This means that poll() should not wait. */

			return pfd->events & ZSOCK_POLLOUT ? -EALREADY : 0;
		}

		case ZFD_IOCTL_POLL_UPDATE: {
			struct zsock_pollfd *pfd = va_arg(args, struct zsock_pollfd *);

			pfd->revents |= pfd->events & ZSOCK_POLLOUT;

			return 0;
		}

		case ZVFS_F_GETFL:
			return ZVFS_O_RDWR | ZVFS_O_NONBLOCK;

		case ZVFS_F_SETFL:
			return 0;

		default:
			errno = EOPNOTSUPP;
			return -1;
	}
}

static const struct fd_op_vtable stream_vtable = {
	.read = stream_read,
	.write = stream_write,
	.close = stream_close,
	.ioctl = stream_ioctl,
};

int ocre_platform_open_stream(const struct ocre_platform_stream *stream)
{
	struct ocre_platform_stream *copy = malloc(sizeof(*copy));
	if (!copy) {
		errno = ENOMEM;
		return -1;
	}

	*copy = *stream;

	int fd = zvfs_reserve_fd();
	if (fd < 0) {
		free(copy);
		return -1;
	}

	zvfs_finalize_fd(fd, copy, &stream_vtable);

	return fd;
}

bool ocre_platform_is_stream(int fd)
{
	const int saved_errno = errno;
	const bool ret = fd >= 0 && zvfs_get_fd_obj(fd, &stream_vtable, EBADF);

	errno = saved_errno;

	return ret;
}

bool ocre_platform_wait_for_space(int fd, int timeout_ms)
{
	struct zsock_pollfd pfd = {.fd = fd, .events = ZSOCK_POLLOUT};
	const struct ocre_platform_stream *stream =
		ocre_platform_is_stream(fd) ? zvfs_get_fd_obj(fd, &stream_vtable, EBADF) : NULL;

	return stream && stream->wait ? stream->wait(stream->arg, timeout_ms) : zsock_poll(&pfd, 1, timeout_ms) != 0;
}
