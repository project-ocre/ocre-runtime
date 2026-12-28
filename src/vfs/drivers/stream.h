/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_STREAM_H
#define OCRE_VFS_STREAM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <ocre/platform/config.h>
#include <ocre/vfs.h>

/**
 * @file
 * @brief How the connections of the drivers stream and pipe reach the other containers
 *
 * There are two versions of these functions: with sockets for Linux, where each container is in its own process, and in
 * memory for the systems where all of them are in the same one.
 *
 * A stream is a server, or one side of a connection. The functions never wait, and they return a negative errno value
 * on failure. They are only called by the drivers, for its own file, so not at the same time for the same stream. The
 * other side can be used at the same time.
 *
 * Clients that a server can have in its queue, and the largest packet, are the same everywhere. The rest is not: a
 * stream holds CONFIG_OCRE_VFS_STREAM_SIZE bytes in each direction in memory, and more on Linux.
 */

/** A server, or one side of a connection */
struct ocre_vfs_stream;

/** What a stream is */
enum ocre_vfs_stream_role {
	OCRE_VFS_STREAM_SERVER, /**< Waits for clients. There can only be one with the same name. */
	OCRE_VFS_STREAM_CLIENT, /**< Connects to the server with this name */
	OCRE_VFS_STREAM_PIPE,	/**< One of the two sides of a pipe. The first one does not wait for the second one. */
};

/**
 * @brief Open a stream
 *
 * On the same bus, the names of pipes are separate from the ones of servers.
 *
 * A side of a pipe that was not opened for reading, or for writing, ends this direction as shutdown() does. If a side
 * leaves, the next one that opens the pipe gets a new one, also if the other side still has the old one.
 *
 * @param directory The one of the bus. It and the name have to stay valid until the stream is closed.
 * @param name The name of the server or of the pipe
 * @param role What to open
 * @param packet If each write is a packet, which is read as a whole
 * @param file The file, for ocre_vfs_notify()
 * @param[in,out] stream The first time, the pointer has to be NULL. After this, the stream has to be closed if it is
 * not NULL, also after a failure.
 *
 * @return 0 on success. -EAGAIN means that this takes time, for example because the queue of the server is full. Then
 * call it again with the same stream when ocre_vfs_stream_poll() says so, until it returns something else. The other
 * errors are:
 * - -EADDRINUSE: there is already a server with this name
 * - -ECONNREFUSED: there is no server for this client
 * - -EBUSY: the pipe already has two sides
 * - -EPROTOTYPE: only one of the sides uses packets
 */
int ocre_vfs_stream_open(const char *directory, const char *name, enum ocre_vfs_stream_role role, bool packet,
			 struct ocre_vfs_file *file, struct ocre_vfs_stream **stream);

/**
 * @brief Take the next client from the queue
 *
 * @param server The server
 * @param file The file of the client
 * @param[out] stream The connection to the client
 *
 * @return 0 on success, or -EAGAIN if there is no client. After a failure, the client is still there.
 */
int ocre_vfs_stream_accept(struct ocre_vfs_stream *server, struct ocre_vfs_file *file, struct ocre_vfs_stream **stream);

/**
 * @brief Read from a connection
 *
 * @return The number of bytes, or -EAGAIN if there is nothing yet. After the other side has ended, this is the data
 * that is left, and then 0. If it did not read everything, there is -ECONNRESET once in between, but not for a pipe. If
 * a packet does not fit, this fails with -EMSGSIZE and keeps it.
 */
ssize_t ocre_vfs_stream_read(struct ocre_vfs_stream *stream, void *buffer, size_t size);

/**
 * @brief Write to a connection
 *
 * @return The number of bytes. It can be only a part, but not of a packet. -EAGAIN if there is no room now, and -EPIPE
 * if nobody can read it anymore.
 */
ssize_t ocre_vfs_stream_write(struct ocre_vfs_stream *stream, const void *buffer, size_t size);

/** The same as poll() of a driver, for a server, a connection, or a stream that still waits to be connected */
int ocre_vfs_stream_poll(struct ocre_vfs_stream *stream, int64_t *timeout);

/**
 * @brief End one direction of a connection, or both, as shutdown() does. Not for a server.
 *
 * A pipe forgets what was not read.
 *
 * @param how OCRE_VFS_READ, OCRE_VFS_WRITE or both
 */
int ocre_vfs_stream_shutdown(struct ocre_vfs_stream *stream, int how);

/**
 * @brief Close a stream
 *
 * What this side wrote can still be read by the other one, if it is there. Clients in the queue of a server get
 * -ECONNRESET.
 */
void ocre_vfs_stream_close(struct ocre_vfs_stream *stream);

#endif /* OCRE_VFS_STREAM_H */
