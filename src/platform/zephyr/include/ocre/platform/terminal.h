/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_TERMINAL_H
#define OCRE_PLATFORM_TERMINAL_H

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <unistd.h>

#include <ocre/platform/stream.h>

/**
 * @file
 * @brief The shell already gives every key immediately, and there are no signals. Check the other file with this name.
 */

/** The shell of the user, while they are attached to a container */
struct ocre_platform_terminal {
	int input;	    /**< What the container can read */
	bool raw;	    /**< Somebody can type in it */
	sigset_t wait_mask; /**< Only for ocre_platform_wait(), which ignores it */
};

/**
 * @brief Find out if somebody can type in this shell
 *
 * A shell where somebody types is a stream. Without a user, for example with MCUmgr, there is no input.
 */
static inline bool ocre_platform_is_terminal(int fd)
{
	return ocre_platform_is_stream(fd);
}

/**
 * @brief Only fill the structure. There is nothing to change in the shell.
 */
static inline void ocre_platform_terminal_open(struct ocre_platform_terminal *terminal, int fd)
{
	*terminal = (struct ocre_platform_terminal){.input = fd, .raw = ocre_platform_is_terminal(fd)};
}

/**
 * @brief There is nothing to restore
 */
static inline void ocre_platform_terminal_close(const struct ocre_platform_terminal *terminal)
{
	(void)terminal;
}

/**
 * @brief Read what is there, without waiting
 *
 * A stream never blocks. Everything else that has something to read tells it with poll(): this is a client in the
 * network.
 *
 * @return Same as read(). If there is nothing yet, -1, and errno is EAGAIN.
 */
static inline ssize_t ocre_platform_read_available(int fd, void *data, size_t size)
{
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	if (!ocre_platform_is_stream(fd) && poll(&pfd, 1, 0) <= 0) {
		errno = EAGAIN;
		return -1;
	}

	return read(fd, data, size);
}

/**
 * @brief Wait for something that the user types, and read it. It is not possible to wait for a stream with poll().
 *
 * @return Same as read()
 */
static inline ssize_t ocre_platform_terminal_read(const struct ocre_platform_terminal *terminal, void *data,
						  size_t size)
{
	ssize_t len;

	while ((len = read(terminal->input, data, size)) < 0 && errno == EAGAIN) {
		usleep(20000);
	}

	return len;
}

/** There are no signals. Check ocre_platform_signals_hold(). */
struct ocre_platform_signals {
	sigset_t wait_mask; /**< Only for ocre_platform_wait(), which ignores it */
	int arrived;	    /**< Always 0 */
};

/**
 * @brief Nothing can end the program, so nothing arrives
 */
static inline bool ocre_platform_signals_hold(struct ocre_platform_signals *signals)
{
	*signals = (struct ocre_platform_signals){0};

	return true;
}

/**
 * @brief There is nothing to do
 */
static inline void ocre_platform_signals_release(const struct ocre_platform_signals *signals)
{
	(void)signals;
}

#endif /* OCRE_PLATFORM_TERMINAL_H */
