/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_TAKE_FD_H
#define OCRE_TEST_TAKE_FD_H

/**
 * @file
 * @brief File descriptors that are in use, so that nobody else gets them
 *
 * Zephyr has no dup(). There, it is a file that fails whenever somebody uses it.
 */

#include <unistd.h>

#ifdef __ZEPHYR__
#include <errno.h>
#include <stdarg.h>

#include <zephyr/net/socket.h>
#include <zephyr/sys/fdtable.h>

static inline ssize_t taken_read(void *obj, void *data, size_t size)
{
	(void)obj;
	(void)data;
	(void)size;
	errno = EIO;

	return -1;
}

static inline ssize_t taken_write(void *obj, const void *data, size_t size)
{
	(void)obj;
	(void)data;
	(void)size;
	errno = EIO;

	return -1;
}

static inline int taken_ioctl(void *obj, unsigned int request, va_list args)
{
	(void)obj;

	if (request == ZFD_IOCTL_POLL_PREPARE) {
		return -EALREADY; /* There is no need to wait */
	}

	if (request == ZFD_IOCTL_POLL_UPDATE) {
		va_arg(args, struct zsock_pollfd *)->revents |= ZSOCK_POLLERR;
		return 0;
	}

	errno = EIO;

	return -1;
}
#endif

/** @brief Use the lowest one that is free. Returns it, or a negative value if there is none left. */
static inline int take_fd(void)
{
#ifdef __ZEPHYR__
	static const struct fd_op_vtable vtable = {.read = taken_read, .write = taken_write, .ioctl = taken_ioctl};
	const int fd = zvfs_reserve_fd();

	if (fd >= 0) {
		zvfs_finalize_fd(fd, (void *)&vtable, &vtable);
	}

	return fd;
#else
	return dup(STDIN_FILENO);
#endif
}

#endif /* OCRE_TEST_TAKE_FD_H */
