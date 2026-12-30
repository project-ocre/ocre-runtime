/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <nuttx/fs/fs.h>
#include <nuttx/poll.h>

#include <ocre/platform/stream.h>

/* NuttX makes eventfd() and similar functions in the same way: a file descriptor of a driver that has no name. The
 * applications can only use this in a flat build.
 */

static ssize_t stream_read(struct file *filep, char *buffer, size_t size)
{
	const struct ocre_platform_stream *stream = filep->f_priv;

	if (!stream->read) {
		return -EBADF;
	}

	ssize_t len = stream->read(stream->arg, buffer, size);

	return len == OCRE_PLATFORM_STREAM_END ? 0 : len ? len : -EAGAIN;
}

static ssize_t stream_write(struct file *filep, const char *buffer, size_t size)
{
	const struct ocre_platform_stream *stream = filep->f_priv;

	if (!stream->write) {
		return -EBADF;
	}

	return stream->write(stream->arg, buffer, size) ? (ssize_t)size : -errno;
}

/* The copies of the file descriptor have the same file, so this is only called for the last one */
static int stream_close(struct file *filep)
{
	struct ocre_platform_stream *stream = filep->f_priv;

	if (stream->close) {
		stream->close(stream->arg);
	}

	free(stream);

	return 0;
}

static int stream_poll(struct file *filep, struct pollfd_s *fds, bool setup)
{
	/* It is always possible to write */

	if (setup && (fds->events & POLLOUT)) {
		poll_notify(&fds, 1, POLLOUT);
	}

	return 0;
}

static const struct file_operations stream_ops = {
	.close = stream_close,
	.read = stream_read,
	.write = stream_write,
	.poll = stream_poll,
};

static struct inode stream_inode = {
	.i_crefs = 1,
	.i_flags = FSNODEFLAG_TYPE_DRIVER,
	.u.i_ops = &stream_ops,
	.i_mode = 0666,
};

int ocre_platform_open_stream(const struct ocre_platform_stream *stream)
{
	struct ocre_platform_stream *copy = malloc(sizeof(*copy));
	if (!copy) {
		errno = ENOMEM;
		return -1;
	}

	*copy = *stream;

	/* The argument is only valid for this program, so the ones that it starts must not have the file descriptor */

	int fd = file_allocate_from_inode(&stream_inode, O_RDWR | O_NONBLOCK | O_CLOEXEC, 0, copy, 0);
	if (fd < 0) {
		free(copy);
		errno = -fd;
		return -1;
	}

	return fd;
}

bool ocre_platform_wait_for_space(int fd, int timeout_ms)
{
	struct file *filep;
	struct pollfd pfd = {.fd = fd, .events = POLLOUT};

	if (file_get(fd, &filep) < 0) {
		return true;
	}

	/* The file cannot be closed until file_put(), so its functions are still valid */

	const struct ocre_platform_stream *stream = filep->f_inode == &stream_inode ? filep->f_priv : NULL;
	const bool ret =
		stream && stream->wait ? stream->wait(stream->arg, timeout_ms) : poll(&pfd, 1, timeout_ms) != 0;

	file_put(filep);

	return ret;
}
