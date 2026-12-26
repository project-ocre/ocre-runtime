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

/*
 * How the connections of the driver stream reach the other containers. There are two versions of these functions: with
 * sockets for Linux, where each container is in its own process, and in memory for the systems where all of them are in
 * the same one.
 *
 * A stream is a server, or one side of a connection. The functions never wait, and they return a negative errno value
 * on failure. They are only called by the driver, for its own file, so not at the same time for the same stream. The
 * other side can be used at the same time.
 *
 * directory is the one of the bus. It and the name have to stay valid until the stream is closed.
 */

/* Clients that a server can have in its queue, and the largest packet, are the same everywhere. The rest is not: a
 * stream holds CONFIG_OCRE_VFS_STREAM_SIZE bytes in each direction in memory, and more on Linux. */

struct ocre_vfs_stream;

/* Starts a server. -EADDRINUSE if there is already one with this name. */

int ocre_vfs_stream_listen(const char *directory, const char *name, bool packet, struct ocre_vfs_file *file,
			   struct ocre_vfs_stream **server);

/* Connects to a server: -ECONNREFUSED if there is none, and -EPROTOTYPE if only one of them uses packets.
 *
 * If the queue of the server is full, returns -EAGAIN and sets *stream, which has to be NULL the first time. Then call
 * it again with the same one when ocre_vfs_stream_poll() says so, until it returns something else. The stream has to be
 * closed in any case. */

int ocre_vfs_stream_connect(const char *directory, const char *name, bool packet, struct ocre_vfs_file *file,
			    struct ocre_vfs_stream **stream);

/* Takes the next client from the queue, or -EAGAIN. After a failure, the client is still there. */

int ocre_vfs_stream_accept(struct ocre_vfs_stream *server, struct ocre_vfs_file *file, struct ocre_vfs_stream **stream);

/* After the other side has ended, returns the data that is left, then -ECONNRESET once if the other side did not read
 * everything, and then 0. If a packet does not fit, fails with -EMSGSIZE and keeps it. */

ssize_t ocre_vfs_stream_read(struct ocre_vfs_stream *stream, void *buffer, size_t size);

/* Can write a part, but not of a packet. -EPIPE if nobody can read it anymore. */

ssize_t ocre_vfs_stream_write(struct ocre_vfs_stream *stream, const void *buffer, size_t size);

/* The same as poll() of a driver, for a server, a connection, or a stream that still waits to be connected */

int ocre_vfs_stream_poll(struct ocre_vfs_stream *stream, int64_t *timeout);

/* how is OCRE_VFS_READ, OCRE_VFS_WRITE or both. Only for a connection. */

int ocre_vfs_stream_shutdown(struct ocre_vfs_stream *stream, int how);

/* What this side wrote can still be read by the other one. Clients in the queue of a server get -ECONNRESET. */

void ocre_vfs_stream_close(struct ocre_vfs_stream *stream);

#endif /* OCRE_VFS_STREAM_H */
