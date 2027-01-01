/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_LOCAL_H
#define OCRE_PLATFORM_LOCAL_H

#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/**
 * @file
 * @brief A connection between the client and the server on the same system. The client can send its files along.
 *
 * On Linux and NuttX, it is a local socket with a path. On Zephyr, both ends are in the same firmware, and there is
 * only one server, so the path is ignored.
 *
 * The connection is a file descriptor for poll(), send(), recv() and close(). If the other end is closed, poll() tells
 * it with POLLHUP, also if it was asked for nothing.
 */

/** How many files can be sent along: stdin, stdout and stderr */
#define OCRE_PLATFORM_LOCAL_FILES 3

/**
 * @brief Wait for clients. This is not for the daemon on Linux, which has more to check.
 *
 * @return A file descriptor that can be read when there is a new client, or negative on failure. In this case errno is
 * set. It is EADDRINUSE if there already is a server.
 */
int ocre_platform_local_listen(const char *path);

/**
 * @brief Get the connection to the next client. It does not block if the listener can be read.
 *
 * @return The connection, or negative on failure
 */
int ocre_platform_local_accept(int listener);

/**
 * @brief Connect to the server
 *
 * @return The connection, or negative on failure. In this case errno is set.
 */
int ocre_platform_local_connect(const char *path);

/**
 * @brief Send all the bytes, and the file descriptors along with the first one
 *
 * @return 0 on success, negative on failure. In this case errno is set.
 */
int ocre_platform_local_send(int s, const void *data, size_t len, const int *fds, size_t fd_count);

/**
 * @brief Check if the other end has received everything that was sent
 *
 * Then the buffer of the connection is empty, so a short message fits, and send() does not have to wait.
 *
 * @return true if nothing is left. Also false if the system cannot tell it.
 */
bool ocre_platform_local_is_read(int s);

/**
 * @brief Receive available bytes and file descriptors
 *
 * The received file descriptors are copies, so they have to be closed too. They are appended to the array. If there are
 * too many, the extra ones are closed and it fails with EPROTO. If this process cannot open more files, it fails with
 * EMFILE, and on Zephyr with ENOMEM if there is no memory for this. The ones in the array must be closed by the caller,
 * even if it fails.
 *
 * @param s The connection
 * @param buffer Where to store the received bytes
 * @param size Size of the buffer
 * @param fds Array of OCRE_PLATFORM_LOCAL_FILES elements
 * @param[in,out] fd_count Number of file descriptors in the array
 *
 * @return Same as recv(). If there are too many file descriptors, negative, and errno is EPROTO, EMFILE or ENOMEM.
 */
ssize_t ocre_platform_local_receive(int s, void *buffer, size_t size, int *fds, size_t *fd_count);

/**
 * @brief Create a pipe whose ends can be sent along
 *
 * Each end can be closed after it was sent, and has its own O_NONBLOCK. On Zephyr, this is also the only pair of file
 * descriptors where one end can be closed while the other one is in use.
 *
 * @param[out] ends The first one is for reading, and the second one for writing
 * @param size How many bytes can wait in it on Zephyr. The other systems use their own size.
 *
 * @return 0 on success, negative on failure. In this case errno is set.
 */
int ocre_platform_local_pipe(int ends[2], size_t size);

/**
 * @brief Find out if somebody has already tried to read from a pipe, or has waited for something to read
 *
 * This is only available on Zephyr.
 *
 * @param end The end for writing
 *
 * @return false if what is written is maybe never read
 */
bool ocre_platform_local_is_wanted(int end);

/**
 * @brief Throw away what is written to a received file descriptor from now on, because the client is gone
 */
void ocre_platform_local_discard(int fd);

/**
 * @brief Wait until something happens to one of these, as with ppoll() and without a limit
 *
 * One of them can also be a file descriptor of ocre_platform_open_stream(). As poll() cannot wait for it, this reads
 * from it. So only use it if it does not matter what can be read.
 *
 * @param pfds What to wait for, as for poll()
 * @param count How many there are
 * @param mask The signals to block while waiting. Zephyr has no signals, and ignores it.
 *
 * @return Same as ppoll()
 */
int ocre_platform_wait(struct pollfd *pfds, size_t count, const sigset_t *mask);

/**
 * @brief Open a file descriptor that is always at its end, and that ignores what is written
 *
 * @return The file descriptor, or negative on failure. In this case errno is set.
 */
int ocre_platform_open_null(void);

#endif /* OCRE_PLATFORM_LOCAL_H */
