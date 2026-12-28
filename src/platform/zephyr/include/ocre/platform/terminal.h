/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_TERMINAL_H
#define OCRE_PLATFORM_TERMINAL_H

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <unistd.h>

#include <ocre/platform/stream.h>

/* The shell already gives every key immediately, and there are no signals. Check the other file with this name. */

struct ocre_platform_terminal {
	int input;
	bool raw;
	sigset_t wait_mask;
};

/* A shell where somebody types is a stream. Without a user, for example with MCUmgr, there is no input. */
static inline bool ocre_platform_is_terminal(int fd)
{
	return ocre_platform_is_stream(fd);
}

static inline void ocre_platform_terminal_open(struct ocre_platform_terminal *terminal, int fd)
{
	*terminal = (struct ocre_platform_terminal){.input = fd, .raw = ocre_platform_is_terminal(fd)};
}

static inline void ocre_platform_terminal_close(const struct ocre_platform_terminal *terminal)
{
	(void)terminal;
}

/* A stream never blocks. For everything else, there is nothing to read. */
static inline ssize_t ocre_platform_read_available(int fd, void *data, size_t size)
{
	if (!ocre_platform_is_stream(fd)) {
		errno = EAGAIN;
		return -1;
	}

	return read(fd, data, size);
}

#endif /* OCRE_PLATFORM_TERMINAL_H */
