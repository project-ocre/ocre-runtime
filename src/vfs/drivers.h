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

/**
 * @file
 * @brief The drivers of Ocre
 *
 * Each one only exists if its option is enabled. docs/using/vfs describes what the containers see.
 */

extern const struct ocre_vfs_driver ocre_vfs_image_driver;	/**< The files of the image. Only Ocre uses it */
extern const struct ocre_vfs_driver ocre_vfs_null_driver;	/**< A file that is always empty */
extern const struct ocre_vfs_driver ocre_vfs_random_driver;	/**< Random numbers, also for keys */
extern const struct ocre_vfs_driver ocre_vfs_timer_driver;	/**< A file to read each time that a timer expires */
extern const struct ocre_vfs_driver ocre_vfs_timerfd_driver;	/**< A file that works like a timerfd of Linux */
extern const struct ocre_vfs_driver ocre_vfs_tcp_client_driver; /**< A connection to a server */
extern const struct ocre_vfs_driver ocre_vfs_tcp_server_driver; /**< A server, for accept() */
extern const struct ocre_vfs_driver ocre_vfs_net_driver;	/**< The whole network: TCP, UDP and names */
extern const struct ocre_vfs_driver ocre_vfs_bind_driver;	/**< A file or a directory of the host */
extern const struct ocre_vfs_driver ocre_vfs_messages_driver;	/**< Messages from one container to others */
extern const struct ocre_vfs_driver ocre_vfs_stream_driver;	/**< Connections between a server and its clients */
extern const struct ocre_vfs_driver ocre_vfs_pipe_driver;	/**< Connections between exactly two containers */
extern const struct ocre_vfs_driver ocre_vfs_gpio_driver;	/**< A pin of the board */
extern const struct ocre_vfs_driver ocre_vfs_mmio_driver;	/**< The registers of a device */

struct ocre_vfs_image;

/**
 * @brief Forget a list of the containers if the program that had them is gone. Check ocre_vfs_forget().
 *
 * To be called with the lock of the list, before anything is added to it.
 *
 * @param program A static variable for this list, which starts with 0
 *
 * @return true if the list is from another program, and has to be empty now. Only once for each program.
 */
bool ocre_vfs_is_other_program(unsigned int *program);

/** @brief Get the image of the container. To be called by mount() of the driver for it. NULL if there is none. */
const struct ocre_vfs_image *ocre_vfs_get_image(const struct ocre_vfs_options *options);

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
