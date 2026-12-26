/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_DRIVERS_H
#define OCRE_VFS_DRIVERS_H

#include <errno.h>
#include <string.h>

#include <ocre/vfs.h>

/* The drivers of Ocre */

extern const struct ocre_vfs_driver ocre_vfs_null_driver;
extern const struct ocre_vfs_driver ocre_vfs_timer_driver;
extern const struct ocre_vfs_driver ocre_vfs_timerfd_driver;
extern const struct ocre_vfs_driver ocre_vfs_tcp_client_driver;
extern const struct ocre_vfs_driver ocre_vfs_tcp_server_driver;
extern const struct ocre_vfs_driver ocre_vfs_net_driver;
extern const struct ocre_vfs_driver ocre_vfs_bind_driver;
extern const struct ocre_vfs_driver ocre_vfs_messages_driver;
extern const struct ocre_vfs_driver ocre_vfs_stream_driver;
extern const struct ocre_vfs_driver ocre_vfs_pipe_driver;

/* Only on Zephyr and NuttX */

extern const struct ocre_vfs_driver ocre_vfs_gpio_driver;
extern const struct ocre_vfs_driver ocre_vfs_mmio_driver;

/**
 * @brief Copy the first line of what a container wrote, without the end of the line
 *
 * For a file where each line is a command. A program that writes through a buffer, as stdio.h does, can send several
 * lines in one write. The driver runs the first one and returns its size. The program then writes the rest again, so
 * no command is lost.
 *
 * @param buffer What the container wrote. It is read only once
 * @param size Its size
 * @param[out] line The line as a string
 * @param line_size Size of line
 *
 * @return how many bytes of the buffer the line is, with its end, or -EINVAL if it does not fit
 */
static inline ssize_t ocre_vfs_first_line(const void *buffer, size_t size, char *line, size_t line_size)
{
	const size_t copied = size < line_size ? size : line_size;

	memcpy(line, buffer, copied);

	const char *end = memchr(line, '\n', copied);

	if (!end && copied == line_size) {
		return -EINVAL;
	}

	const size_t len = end ? (size_t)(end - line) : copied;

	line[len] = '\0';

	return (ssize_t)(end ? len + 1 : len);
}

#endif /* OCRE_VFS_DRIVERS_H */
