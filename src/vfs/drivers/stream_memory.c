/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "../drivers.h"
#include "stream.h"

/*
 * For the systems where all the containers are in the same process. A connection has one buffer for each direction, and
 * belongs to both sides together: the last one frees it. For a pipe, it is the same, but the second side comes later.
 */

/* Before each packet */

typedef uint16_t packet_size_t;

#if CONFIG_OCRE_VFS_STREAM_SIZE > 65535
#error "The size of a packet does not fit"
#endif

/* The sides of a connection */

enum {
	CLIENT,
	SERVER,
	SIDES,

	/* Of a pipe */

	FIRST = CLIENT,
	SECOND = SERVER,
};

/* One direction, with the data that one side has to read */

struct direction {
	size_t first;
	size_t count;
	char *data;
	bool ended; /* No data can be added, because one of the sides does not want to continue */
	bool reset; /* The side that reads has to know that the other one did not read everything */
};

struct connection {
	struct ocre_vfs_file *files[SIDES]; /* NULL if this side is closed, or not there yet */
	unsigned int refs;
	bool packet;
	bool is_joined; /* Only for a pipe: the second side came. It can have left since then. */
	size_t capacity;
	struct direction to[SIDES];
	char data[];
};

struct ocre_vfs_stream {
	struct ocre_vfs_file *file;

	/* For a connection */

	struct connection *connection;
	int side;

	/* For the list. It has the servers, the clients that wait because a queue is full, and the sides of pipes. */

	struct ocre_vfs_stream *next;
	enum ocre_vfs_stream_role role;
	const char *directory;
	const char *name;
	bool packet;
	unsigned int count;
	struct connection *queue[]; /* Only for a server */
};

/* Protects everything here. While it is held, it is allowed to call ocre_vfs_notify(). */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct ocre_vfs_stream *streams;
static unsigned int program;

/* The first one that uses the list of another program makes it empty. Everything else needs a stream that is in it. */

static void check_program_locked(void)
{
	if (ocre_vfs_is_other_program(&program)) {
		streams = NULL;
	}
}

static struct ocre_vfs_stream *find_server_locked(const char *directory, const char *name)
{
	for (struct ocre_vfs_stream *stream = streams; stream; stream = stream->next) {
		if (stream->role == OCRE_VFS_STREAM_SERVER && !strcmp(stream->name, name) &&
		    !strcmp(stream->directory, directory)) {
			return stream;
		}
	}

	return NULL;
}

static void add_locked(struct ocre_vfs_stream *stream)
{
	stream->next = streams;
	streams = stream;
}

static void remove_locked(const struct ocre_vfs_stream *stream)
{
	struct ocre_vfs_stream **position = &streams;

	while (*position && *position != stream) {
		position = &(*position)->next;
	}

	if (*position) {
		*position = stream->next;
	}
}

/* The clients that wait try again: there is room in the queue, or the server has ended */

static void notify_waiting_locked(const struct ocre_vfs_stream *server)
{
	for (const struct ocre_vfs_stream *stream = streams; stream; stream = stream->next) {
		if (stream->role == OCRE_VFS_STREAM_CLIENT && !strcmp(stream->name, server->name) &&
		    !strcmp(stream->directory, server->directory)) {
			ocre_vfs_notify(stream->file);
		}
	}
}

static struct connection *new_connection(bool packet)
{
	/* The largest packet always fits */

	const size_t capacity = CONFIG_OCRE_VFS_STREAM_SIZE + (packet ? sizeof(packet_size_t) : 0);
	struct connection *connection = calloc(1, sizeof(*connection) + SIDES * capacity);

	if (!connection) {
		return NULL;
	}

	connection->packet = packet;
	connection->capacity = capacity;

	for (int i = 0; i < SIDES; i++) {
		connection->to[i].data = connection->data + i * capacity;
	}

	return connection;
}

static void notify_locked(const struct connection *connection, int side)
{
	if (connection->files[side]) {
		ocre_vfs_notify(connection->files[side]);
	}
}

/* how is what this side does not want to do anymore: OCRE_VFS_READ, OCRE_VFS_WRITE or both */

static void end_directions_locked(struct connection *connection, int side, int how)
{
	if (how & OCRE_VFS_READ) {
		connection->to[side].ended = true;
	}

	if (how & OCRE_VFS_WRITE) {
		connection->to[!side].ended = true;
	}

	/* Also for other threads that wait for this side */

	notify_locked(connection, side);
	notify_locked(connection, !side);
}

static int connect_locked(struct ocre_vfs_stream *stream)
{
	struct ocre_vfs_stream *server = find_server_locked(stream->directory, stream->name);

	if (!server) {
		return -ECONNREFUSED;
	}

	if (server->packet != stream->packet) {
		return -EPROTOTYPE;
	}

	if (server->count == CONFIG_OCRE_VFS_STREAM_QUEUE) {
		return -EAGAIN;
	}

	stream->connection = new_connection(stream->packet);
	if (!stream->connection) {
		return -ENOMEM;
	}

	/* The queue has the other side */

	stream->connection->refs = SIDES;
	stream->side = CLIENT;
	stream->connection->files[CLIENT] = stream->file;
	server->queue[server->count++] = stream->connection;
	ocre_vfs_notify(server->file);

	return 0;
}

/* Finds the connection of a pipe that waits for its second side. NULL if a new one is needed. */

static int find_pipe_locked(const struct ocre_vfs_stream *pipe, struct connection **connection)
{
	*connection = NULL;

	for (const struct ocre_vfs_stream *stream = streams; stream; stream = stream->next) {
		if (stream->role != OCRE_VFS_STREAM_PIPE || strcmp(stream->name, pipe->name) ||
		    strcmp(stream->directory, pipe->directory)) {
			continue;
		}

		if (!stream->connection->is_joined) {
			*connection = stream->connection;
			return stream->packet == pipe->packet ? 0 : -EPROTOTYPE;
		}

		/* If one side has left, the other one only reads what is left. This does not concern the new pipe. */

		if (stream->connection->refs == SIDES) {
			return -EBUSY;
		}
	}

	return 0;
}

static int open_pipe_locked(struct ocre_vfs_stream *stream)
{
	struct connection *connection;
	int rc = find_pipe_locked(stream, &connection);

	if (rc) {
		return rc;
	}

	if (connection) {
		stream->side = SECOND;
		connection->is_joined = true;
	} else {
		stream->side = FIRST;
		connection = new_connection(stream->packet);
		if (!connection) {
			return -ENOMEM;
		}
	}

	stream->connection = connection;
	connection->refs++;
	connection->files[stream->side] = stream->file;
	end_directions_locked(connection, stream->side, ~stream->file->flags);

	return 0;
}

int ocre_vfs_stream_open(const char *directory, const char *name, enum ocre_vfs_stream_role role, bool packet,
			 struct ocre_vfs_file *file, struct ocre_vfs_stream **stream)
{
	const bool is_new = !*stream;
	int rc = 0;

	if (is_new) {
		const size_t queue = role == OCRE_VFS_STREAM_SERVER ? CONFIG_OCRE_VFS_STREAM_QUEUE : 0;

		*stream = calloc(1, sizeof(**stream) + queue * sizeof((*stream)->queue[0]));
		if (!*stream) {
			return -ENOMEM;
		}

		(*stream)->file = file;
		(*stream)->role = role;
		(*stream)->directory = directory;
		(*stream)->name = name;
		(*stream)->packet = packet;
	}

	pthread_mutex_lock(&lock);
	check_program_locked();

	switch (role) {
		case OCRE_VFS_STREAM_SERVER:
			rc = find_server_locked(directory, name) ? -EADDRINUSE : 0;
			break;
		case OCRE_VFS_STREAM_CLIENT:
			rc = connect_locked(*stream);
			break;
		case OCRE_VFS_STREAM_PIPE:
			rc = open_pipe_locked(*stream);
			break;
	}

	/* The list has the ones that others look for: a client only while it waits */

	const bool in_list = role == OCRE_VFS_STREAM_CLIENT ? rc == -EAGAIN : !rc;

	if (is_new && in_list) {
		add_locked(*stream);
	} else if (!is_new && !in_list) {
		remove_locked(*stream);
	}

	pthread_mutex_unlock(&lock);

	return rc;
}

int ocre_vfs_stream_accept(struct ocre_vfs_stream *server, struct ocre_vfs_file *file, struct ocre_vfs_stream **stream)
{
	struct ocre_vfs_stream *new_stream = calloc(1, sizeof(*new_stream));

	if (!new_stream) {
		return -ENOMEM;
	}

	pthread_mutex_lock(&lock);

	const bool has_client = server->count;

	if (has_client) {
		new_stream->file = file;
		new_stream->role = OCRE_VFS_STREAM_CLIENT;
		new_stream->side = SERVER;
		new_stream->connection = server->queue[0];
		new_stream->connection->files[SERVER] = file;
		memmove(&server->queue[0], &server->queue[1], --server->count * sizeof(server->queue[0]));
		notify_waiting_locked(server);
	}

	pthread_mutex_unlock(&lock);

	if (!has_client) {
		free(new_stream);
		return -EAGAIN;
	}

	*stream = new_stream;

	return 0;
}

/* The caller checked that there is enough data, or enough room */

static void copy_out(const struct connection *connection, struct direction *from, void *buffer, size_t size)
{
	const size_t until_end = connection->capacity - from->first;
	const size_t piece = size < until_end ? size : until_end;

	memcpy(buffer, from->data + from->first, piece);
	memcpy((char *)buffer + piece, from->data, size - piece);
	from->first = (from->first + size) % connection->capacity;
	from->count -= size;
}

static void copy_in(const struct connection *connection, struct direction *to, const void *buffer, size_t size)
{
	const size_t start = (to->first + to->count) % connection->capacity;
	const size_t until_end = connection->capacity - start;
	const size_t piece = size < until_end ? size : until_end;

	memcpy(to->data + start, buffer, piece);
	memcpy(to->data, (const char *)buffer + piece, size - piece);
	to->count += size;
}

static ssize_t read_locked(const struct connection *connection, struct direction *from, void *buffer, size_t size)
{
	if (!from->count) {
		const bool reset = from->reset;

		from->reset = false;

		return !from->ended ? -EAGAIN : reset ? -ECONNRESET : 0;
	}

	if (connection->packet) {
		const struct direction before = *from;
		packet_size_t packet_size;

		copy_out(connection, from, &packet_size, sizeof(packet_size));

		if (packet_size > size) {
			*from = before;
			return -EMSGSIZE;
		}

		size = packet_size;
	} else if (size > from->count) {
		size = from->count;
	}

	copy_out(connection, from, buffer, size);

	return (ssize_t)size;
}

ssize_t ocre_vfs_stream_read(struct ocre_vfs_stream *stream, void *buffer, size_t size)
{
	struct connection *connection = stream->connection;

	pthread_mutex_lock(&lock);

	ssize_t rc = read_locked(connection, &connection->to[stream->side], buffer, size);

	if (rc > 0) {
		/* There is room again */

		notify_locked(connection, !stream->side);
	}

	pthread_mutex_unlock(&lock);

	return rc;
}

static ssize_t write_locked(const struct connection *connection, struct direction *to, const void *buffer, size_t size)
{
	const size_t room = connection->capacity - to->count;

	if (to->ended) {
		return -EPIPE;
	}

	if (connection->packet) {
		const packet_size_t packet_size = (packet_size_t)size;

		if (room < sizeof(packet_size) + size) {
			return -EAGAIN;
		}

		copy_in(connection, to, &packet_size, sizeof(packet_size));
	} else if (!room) {
		return -EAGAIN;
	} else if (size > room) {
		size = room;
	}

	copy_in(connection, to, buffer, size);

	return (ssize_t)size;
}

ssize_t ocre_vfs_stream_write(struct ocre_vfs_stream *stream, const void *buffer, size_t size)
{
	struct connection *connection = stream->connection;

	pthread_mutex_lock(&lock);

	ssize_t rc = write_locked(connection, &connection->to[!stream->side], buffer, size);

	if (rc > 0) {
		notify_locked(connection, !stream->side);
	}

	pthread_mutex_unlock(&lock);

	return rc;
}

/* What changes later always calls ocre_vfs_notify(), so there is no timeout */

int ocre_vfs_stream_poll(struct ocre_vfs_stream *stream, int64_t *timeout)
{
	const struct connection *connection = stream->connection;
	int events = 0;

	pthread_mutex_lock(&lock);

	if (connection) {
		const struct direction *from = &connection->to[stream->side];
		const struct direction *to = &connection->to[!stream->side];

		/* With packets, only if every packet fits. A smaller one can fit before. */

		const bool has_room = connection->packet ? !to->count : to->count < connection->capacity;

		events = (from->count || from->ended ? OCRE_VFS_READ : 0) |
			 (has_room || to->ended ? OCRE_VFS_WRITE : 0) |
			 (from->ended && to->ended ? OCRE_VFS_HANGUP : 0);
	} else if (stream->count) {
		events = OCRE_VFS_READ;
	}

	pthread_mutex_unlock(&lock);

	return events;
}

int ocre_vfs_stream_shutdown(struct ocre_vfs_stream *stream, int how)
{
	struct connection *connection = stream->connection;

	pthread_mutex_lock(&lock);

	end_directions_locked(connection, stream->side, how);

	if (stream->role == OCRE_VFS_STREAM_PIPE && (how & OCRE_VFS_READ)) {
		connection->to[stream->side].count = 0;
	}

	pthread_mutex_unlock(&lock);

	return 0;
}

/* accepted is false if the server ends before it knew this client */

static void end_side_locked(struct connection *connection, int side, bool accepted)
{
	struct direction *from = &connection->to[side];
	struct direction *to = &connection->to[!side];

	to->reset = to->reset || from->count || !accepted;
	from->count = 0;
	connection->files[side] = NULL;
	end_directions_locked(connection, side, OCRE_VFS_READ | OCRE_VFS_WRITE);

	if (!--connection->refs) {
		free(connection);
	}
}

void ocre_vfs_stream_close(struct ocre_vfs_stream *stream)
{
	pthread_mutex_lock(&lock);

	remove_locked(stream);

	if (stream->connection) {
		if (stream->role == OCRE_VFS_STREAM_PIPE) {
			/* The other side does not get an error for what was not read. Linux cannot tell it. */

			stream->connection->to[stream->side].count = 0;
		}

		end_side_locked(stream->connection, stream->side, true);
	}

	for (unsigned int i = 0; i < stream->count; i++) {
		end_side_locked(stream->queue[i], SERVER, false);
	}

	if (stream->role == OCRE_VFS_STREAM_SERVER) {
		notify_waiting_locked(stream);
	}

	pthread_mutex_unlock(&lock);

	free(stream);
}
