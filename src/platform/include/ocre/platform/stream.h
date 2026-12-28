/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_STREAM_H
#define OCRE_PLATFORM_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/** What a file descriptor of ocre_platform_open_stream() does. The functions run in the thread that uses it. */
struct ocre_platform_stream {
	/** Has to take all the data. Returns false if there is nobody to read it anymore. Then write() fails with
	 * EPIPE. NULL if there is nothing to write to. */
	bool (*write)(void *arg, const void *data, size_t len);

	/**
	 * Returns how many bytes it has read, without waiting. Negative if there will never be more, and read() fails
	 * with this error. NULL if there is nothing to read from.
	 */
	ssize_t (*read)(void *arg, void *data, size_t size);

	/** Called when the last file descriptor for it is closed. Can be NULL. */
	void (*close)(void *arg);

	void *arg; /**< For the functions */
};

/**
 * @brief Open a file descriptor that calls functions
 *
 * This is only available on NuttX and Zephyr.
 *
 * If there is nothing to read, read() fails with EAGAIN. It is not possible to wait for it with poll().
 *
 * @param stream The functions. This is copied, but the argument must be valid until the file descriptor is closed.
 *
 * @return The file descriptor, or -1 on failure. It should be closed with close().
 */
int ocre_platform_open_stream(const struct ocre_platform_stream *stream);

/**
 * @brief Find out if a file descriptor is one of these. This is only available on Zephyr.
 */
bool ocre_platform_is_stream(int fd);

#endif /* OCRE_PLATFORM_STREAM_H */
