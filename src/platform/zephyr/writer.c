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

#include <ocre/platform/writer.h>

struct writer {
	void (*func)(void *arg, const void *data, size_t len);
	void *arg;
};

static ssize_t writer_read(void *obj, void *buf, size_t size)
{
	errno = EBADF;

	return -1;
}

static ssize_t writer_write(void *obj, const void *buf, size_t size)
{
	const struct writer *writer = obj;

	writer->func(writer->arg, buf, size);

	return size;
}

static int writer_close(void *obj)
{
	free(obj);

	return 0;
}

static int writer_ioctl(void *obj, unsigned int request, va_list args)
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
			return ZVFS_O_WRONLY;

		case ZVFS_F_SETFL:
			return 0;

		default:
			errno = EOPNOTSUPP;
			return -1;
	}
}

static const struct fd_op_vtable writer_vtable = {
	.read = writer_read,
	.write = writer_write,
	.close = writer_close,
	.ioctl = writer_ioctl,
};

int ocre_platform_open_writer(void (*func)(void *arg, const void *data, size_t len), void *arg)
{
	struct writer *writer = malloc(sizeof(struct writer));
	if (!writer) {
		errno = ENOMEM;
		return -1;
	}

	*writer = (struct writer){.func = func, .arg = arg};

	int fd = zvfs_reserve_fd();
	if (fd < 0) {
		free(writer);
		return -1;
	}

	zvfs_finalize_fd(fd, writer, &writer_vtable);

	return fd;
}
