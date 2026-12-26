/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/socket.h>
#include <sys/un.h>

#include <ocre/platform/config.h>

#include "../../../vfs/drivers/bus.h"
#include "../../../vfs/drivers/stream.h"
#include "bus_directory.h"

/*
 * With Unix sockets, so the kernel does most of the work, also after a crash. A server is a member of the bus, and
 * listens on the socket next to its file. A client looks for the member with the name of the server.
 */

/* The role in the directory of the bus */

#define ROLE_SERVER	's'

/* The kernel does not tell when there is room in the queue of the server again. So the client looks again after some
 * time, and each time it waits longer. The last value is how often the core wakes up in any case. */

#define FIRST_RETRY_NS	10000000
#define LONGEST_WAIT_NS 1000000000

struct ocre_vfs_stream {
	struct ocre_vfs_file *file;
	int fd;	    /* -1 while it waits to be connected */
	bool reset; /* The other side did not read everything, and the container does not know it yet */
	bool packet;

	/* Only while it waits */

	int64_t retry_at;
	int64_t retry_wait;

	/* Only for a server: its files in the bus */

	int member;
	char *path;
	char *socket_path;
};

static struct ocre_vfs_stream *new_stream(struct ocre_vfs_file *file, bool packet)
{
	struct ocre_vfs_stream *stream = calloc(1, sizeof(*stream));

	if (stream) {
		stream->file = file;
		stream->fd = -1;
		stream->packet = packet;
		stream->member = -1;
	}

	return stream;
}

static int new_socket(bool packet)
{
	int fd = socket(AF_UNIX, (packet ? SOCK_SEQPACKET : SOCK_STREAM) | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);

	if (fd < 0) {
		return -errno;
	}

	return fd;
}

static int open_directory(const char *directory)
{
	int fd = open(directory, O_PATH | O_DIRECTORY | O_CLOEXEC);

	if (fd < 0) {
		return -errno;
	}

	return fd;
}

/* The path of a socket can only have 107 characters, and the one of the working directory can be longer. This one is
 * always short. */

static struct sockaddr_un get_address(int dir, const char *id)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	snprintf(address.sun_path, sizeof(address.sun_path), "/proc/self/fd/%d/.%s", dir, id);

	return address;
}

/* What the functions for the members need */

struct search {
	const char *name;
	const char *own_id; /* Only for a server */
	int dir;	    /* Only for a client */
	int fd;		    /* Only for a client: the socket */
	bool found;
};

static bool is_server(void *arg, const char *name, char role)
{
	const struct search *search = arg;

	return role == ROLE_SERVER && !strcmp(name, search->name);
}

static int find_other(void *arg, const char *name, char role, const char *id, int fd)
{
	const struct search *search = arg;

	return strcmp(id, search->own_id) != 0 ? -EADDRINUSE : 0;
}

static const char *get_id(const struct ocre_vfs_stream *server)
{
	return server->path + strlen(server->path) - OCRE_VFS_BUS_ID_LEN;
}

/* First become a member, and then look for others. So if two servers start at the same time, at least one of them finds
 * the other one. */

static int listen_as_member(struct ocre_vfs_stream *server, const char *directory, const char *name)
{
	const char *id = get_id(server);
	struct search search = {.name = name, .own_id = id};
	int rc = ocre_vfs_bus_for_each(directory, find_other, is_server, &search);

	if (rc) {
		return rc;
	}

	int dir = open_directory(directory);
	if (dir < 0) {
		return dir;
	}

	const struct sockaddr_un address = get_address(dir, id);

	/* The kernel accepts one more than this */

	if (bind(server->fd, (const struct sockaddr *)&address, sizeof(address)) ||
	    listen(server->fd, CONFIG_OCRE_VFS_STREAM_QUEUE - 1)) {
		rc = -errno;
	}

	close(dir);

	return rc;
}

int ocre_vfs_stream_listen(const char *directory, const char *name, bool packet, struct ocre_vfs_file *file,
			   struct ocre_vfs_stream **server)
{
	struct ocre_vfs_stream *stream = new_stream(file, packet);

	if (!stream) {
		return -ENOMEM;
	}

	int rc = ocre_vfs_bus_join(directory, name, ROLE_SERVER, &stream->path);

	if (rc >= 0) {
		const size_t size = strlen(directory) + 2 + OCRE_VFS_BUS_ID_LEN + 1;

		stream->member = rc;
		stream->socket_path = malloc(size);
		rc = stream->socket_path ? new_socket(packet) : -ENOMEM;

		if (stream->socket_path) {
			snprintf(stream->socket_path, size, "%s/.%s", directory, get_id(stream));
		}
	}

	if (rc >= 0) {
		stream->fd = rc;
		rc = listen_as_member(stream, directory, name);
	}

	if (rc) {
		ocre_vfs_stream_close(stream);
		return rc;
	}

	*server = stream;

	return 0;
}

static int connect_to(void *arg, const char *name, char role, const char *id, int fd)
{
	struct search *search = arg;
	const struct sockaddr_un address = get_address(search->dir, id);

	if (!connect(search->fd, (const struct sockaddr *)&address, sizeof(address))) {
		search->found = true;
		return 1;
	}

	/* It does not listen yet, or not anymore */

	if (errno == ENOENT || errno == ECONNREFUSED) {
		return 0;
	}

	return -errno;
}

/* Returns the socket */

static int connect_by_name(const char *directory, const char *name, bool packet)
{
	int dir = open_directory(directory);

	if (dir < 0) {
		/* Nobody used this bus */

		return dir == -ENOENT ? -ECONNREFUSED : dir;
	}

	struct search search = {.name = name, .dir = dir, .fd = new_socket(packet)};
	int rc = search.fd;

	if (rc >= 0) {
		rc = ocre_vfs_bus_for_each(directory, connect_to, is_server, &search);
	}

	close(dir);

	if (search.found) {
		return search.fd;
	}

	if (search.fd >= 0) {
		close(search.fd);
	}

	return rc ? rc : -ECONNREFUSED;
}

int ocre_vfs_stream_connect(const char *directory, const char *name, bool packet, struct ocre_vfs_file *file,
			    struct ocre_vfs_stream **stream)
{
	const bool is_new = !*stream;

	if (is_new) {
		*stream = new_stream(file, packet);
		if (!*stream) {
			return -ENOMEM;
		}
	}

	struct ocre_vfs_stream *client = *stream;
	const int64_t now = ocre_vfs_now();

	if (!is_new && now < client->retry_at) {
		return -EAGAIN;
	}

	int rc = connect_by_name(directory, name, packet);

	if (rc >= 0) {
		client->fd = rc;
		return 0;
	}

	if (rc == -EAGAIN) {
		client->retry_wait = is_new ? FIRST_RETRY_NS : client->retry_wait * 2;

		if (client->retry_wait > LONGEST_WAIT_NS) {
			client->retry_wait = LONGEST_WAIT_NS;
		}

		client->retry_at = now + client->retry_wait;
	}

	return rc;
}

int ocre_vfs_stream_accept(struct ocre_vfs_stream *server, struct ocre_vfs_file *file, struct ocre_vfs_stream **stream)
{
	struct ocre_vfs_stream *client = new_stream(file, server->packet);

	if (!client) {
		return -ENOMEM;
	}

	client->fd = accept4(server->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
	if (client->fd < 0) {
		int rc = -errno;

		free(client);
		return rc;
	}

	*stream = client;

	return 0;
}

static ssize_t receive(const struct ocre_vfs_stream *stream, void *buffer, size_t size)
{
	if (stream->packet) {
		/* The rest of a packet that does not fit would be lost */

		char first;
		ssize_t packet_size = recv(stream->fd, &first, 1, MSG_PEEK | MSG_TRUNC | MSG_DONTWAIT);

		if (packet_size < 0) {
			return -errno;
		}

		if ((size_t)packet_size > size) {
			return -EMSGSIZE;
		}
	}

	ssize_t received = recv(stream->fd, buffer, size, MSG_DONTWAIT);

	return received < 0 ? -errno : received;
}

ssize_t ocre_vfs_stream_read(struct ocre_vfs_stream *stream, void *buffer, size_t size)
{
	ssize_t rc = receive(stream, buffer, size);

	if (rc == -ECONNRESET) {
		/* The kernel tells it only once. With packets, this is before the data that is left. */

		stream->reset = true;
		rc = receive(stream, buffer, size);
	}

	if (!rc && stream->reset) {
		stream->reset = false;
		return -ECONNRESET;
	}

	return rc;
}

ssize_t ocre_vfs_stream_write(struct ocre_vfs_stream *stream, const void *buffer, size_t size)
{
	ssize_t sent = send(stream->fd, buffer, size, MSG_DONTWAIT | MSG_NOSIGNAL);

	if (sent >= 0) {
		return sent;
	}

	if (errno == ECONNRESET) {
		stream->reset = true;
		return -EPIPE;
	}

	return -errno;
}

int ocre_vfs_stream_poll(struct ocre_vfs_stream *stream, int64_t *timeout)
{
	const bool listening = stream->member >= 0;

	if (stream->fd < 0) {
		const int64_t left = stream->retry_at - ocre_vfs_now();

		*timeout = left > 0 ? left : 0;
		return 0;
	}

	struct pollfd pfd = {.fd = stream->fd, .events = listening ? POLLIN : POLLIN | POLLOUT};
	const int events = poll(&pfd, 1, 0) > 0 ? pfd.revents : 0;

	if (events & (POLLERR | POLLHUP | POLLNVAL)) {
		return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}

	const int result = ((events & POLLIN) ? OCRE_VFS_READ : 0) | ((events & POLLOUT) ? OCRE_VFS_WRITE : 0);
	const int missing = (listening ? OCRE_VFS_READ : OCRE_VFS_READ | OCRE_VFS_WRITE) & ~result;

	if (missing) {
		ocre_vfs_watch(stream->file, stream->fd, missing, timeout);
	}

	return result;
}

int ocre_vfs_stream_shutdown(struct ocre_vfs_stream *stream, int how)
{
	int rc = shutdown(stream->fd, how == OCRE_VFS_READ ? SHUT_RD : how == OCRE_VFS_WRITE ? SHUT_WR : SHUT_RDWR);

	return rc ? -errno : 0;
}

void ocre_vfs_stream_close(struct ocre_vfs_stream *stream)
{
	if (stream->fd >= 0) {
		ocre_vfs_unwatch(stream->file);
		close(stream->fd);
	}

	if (stream->member >= 0) {
		/* The socket is the first one: without the other file, nobody would remove it */

		if (stream->socket_path) {
			unlink(stream->socket_path);
			free(stream->socket_path);
		}

		ocre_vfs_bus_leave(stream->member, stream->path);
	}

	free(stream);
}
