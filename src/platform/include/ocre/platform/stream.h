/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_STREAM_H
#define OCRE_PLATFORM_STREAM_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/** What the function read() of a stream returns at the end. Then the read() of the file descriptor returns 0. */
#define OCRE_PLATFORM_STREAM_END INT_MIN

/** What a file descriptor of ocre_platform_open_stream() does. The functions run in the thread that uses it. */
struct ocre_platform_stream {
	/**
	 * Has to take all the data. Returns false if this is not possible. Then write() fails with the errno that this
	 * has set, which is EPIPE if there is nobody to read it anymore. NULL if there is nothing to write to.
	 */
	bool (*write)(void *arg, const void *data, size_t len);

	/**
	 * Returns how many bytes it has read, without waiting: 0 if there is nothing now. Negative if there will never
	 * be more: OCRE_PLATFORM_STREAM_END, or an error, and then read() fails with it. NULL if there is nothing to
	 * read from.
	 */
	ssize_t (*read)(void *arg, void *data, size_t size);

	/**
	 * Wait until write() would not have to wait, because poll() always tells this. Returns false if there is still
	 * no space after this time in milliseconds. NULL if write() never waits for long.
	 */
	bool (*wait)(void *arg, int timeout_ms);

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

/**
 * @brief Wait until there is space for more output
 *
 * This is available on all the systems, for any file descriptor. For the ones of ocre_platform_open_stream(), poll()
 * always tells that there is space, but this knows it.
 *
 * @param fd The file descriptor for the output
 * @param timeout_ms For how long to wait, in milliseconds
 *
 * @return false if there is still no space. true if there is, or if the file descriptor cannot tell it.
 */
bool ocre_platform_wait_for_space(int fd, int timeout_ms);

#endif /* OCRE_PLATFORM_STREAM_H */
