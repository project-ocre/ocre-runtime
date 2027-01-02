/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_MAKE_PIPE_H
#define OCRE_TEST_MAKE_PIPE_H

#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/local.h>

/**
 * @brief Create a small pipe, which is full after a few KB
 *
 * Zephyr has no pipes. There, and also in Ocre, two connected sockets take their place. The difference is that both
 * ends can read and write.
 *
 * @param ends Gets the end to read from, and the one to write to
 */
static inline void make_pipe(int ends[2])
{
#ifdef __ZEPHYR__
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
#else
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
#endif
#ifndef OCRE_TEST_BOARD_DIRECTORY
#ifndef F_SETPIPE_SZ
#error "Define _GNU_SOURCE before the first #include"
#endif
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fcntl(ends[1], F_SETPIPE_SZ, 4096));
#endif
}

/**
 * @brief Create a pipe for this number of bytes, which also tells when the other end was closed
 *
 * In Zephyr, the ends of socketpair() do not. So there, it is the pipe that Ocre uses.
 */
static inline void make_pipe_with_space(int ends[2], size_t size)
{
#ifdef __ZEPHYR__
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_pipe(ends, size));
#else
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fcntl(ends[1], F_SETPIPE_SZ, size));
#endif
}

/** @brief The same for a few bytes */
static inline void make_short_pipe(int ends[2])
{
#ifdef __ZEPHYR__
	make_pipe_with_space(ends, 256);
#else
	make_pipe(ends);
#endif
}

/**
 * @brief Create the two ends of a connection, which can both read and write
 *
 * An end knows when the other one was closed. In Zephyr, the ones of socketpair() do not, so there it is a connection
 * of <ocre/platform/local.h>.
 */
static inline void make_connection(int ends[2])
{
#ifdef __ZEPHYR__
	const int listener = ocre_platform_local_listen(NULL);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
	ends[0] = ocre_platform_local_connect(NULL);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, ends[0]);
	ends[1] = ocre_platform_local_accept(listener);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, ends[1]);
	close(listener);
#else
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
#endif
}

/** @brief Reads and writes of both ends return at once, with EAGAIN if they have to wait */
static inline void never_wait(const int ends[2])
{
	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, fcntl(ends[i], F_SETFL, O_NONBLOCK));
	}
}

/** @brief Get EPIPE, and no signal, if nobody reads what this program writes. Zephyr has no signals. */
static inline void ignore_sigpipe(void)
{
#ifndef __ZEPHYR__
	signal(SIGPIPE, SIG_IGN);
#endif
}

#endif /* OCRE_TEST_MAKE_PIPE_H */
