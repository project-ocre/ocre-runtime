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

#include <sys/epoll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/un.h>

#include <ocre/platform/config.h>

#include "../../../vfs/drivers/bus.h"
#include "../../../vfs/drivers/stream.h"
#include "bus_directory.h"

/*
 * With Unix sockets, so the kernel does most of the work, also after a crash. A server is a member of the bus, and
 * listens on the socket next to its file. A client looks for the member with the name of the server.
 *
 * A pipe has no server, and the second side can come later. A socket cannot keep data for somebody who is not there,
 * and a busy container cannot accept a connection. So these are two FIFOs, one for each direction, next to the file of
 * the first side. The kernel keeps the data while one of the sides has them open.
 *
 * Each side has a lock on the file of the first one: that one as a member, and the second one with a lock of another
 * type. So others know who is there.
 */

/* The roles in the directory of the bus */

#define ROLE_SERVER	 's'
#define ROLE_PIPE	 'p'
#define ROLE_PACKET_PIPE 'k'

/* The file of a pipe has this permission after its second side came */

#define JOINED		 S_IXUSR

/* The names of the files next to the one of the member */

#define HIDDEN_NAME_SIZE (1 + OCRE_VFS_BUS_ID_LEN + sizeof(OCRE_VFS_BUS_BACK))

typedef uint16_t packet_size_t;

#if CONFIG_OCRE_VFS_STREAM_SIZE > 4096 - 2
#error "A packet with its size must not be larger than PIPE_BUF"
#endif

/* The kernel does not tell when there is room in the queue of the server again. So the client looks again after some
 * time, and each time it waits longer. The last value is how often the core wakes up in any case. */

#define FIRST_RETRY_NS	10000000
#define LONGEST_WAIT_NS 1000000000

struct ocre_vfs_stream {
	struct ocre_vfs_file *file;
	enum ocre_vfs_stream_role role;
	bool packet;
	bool is_open;
	int fd; /* The socket, or the end of a pipe for reading. -1 if there is none. */

	/* Not for a pipe: the other side did not read everything, and the container does not know it yet */

	bool reset;
	bool write_ended; /* This side has ended writing with shutdown() */

	/* Only while it waits */

	int64_t retry_at;
	int64_t retry_wait;

	/* Only for a member: its files in the bus. The second side of a pipe has only the descriptor, of the first one.
	 */

	int member;
	char *path;
	char *hidden_path;

	/* Only for a pipe */

	int write_fd;
	int both;    /* To wait for both ends */
	int keeper;  /* Keeps what was written, if the first side ends writing before the second one comes */
	bool first;  /* It created the pipe */
	bool joined; /* The first side knows that the second one came */
	packet_size_t next_size; /* Of a packet, if this was already read */
};

static struct ocre_vfs_stream *new_stream(struct ocre_vfs_file *file, enum ocre_vfs_stream_role role, bool packet)
{
	struct ocre_vfs_stream *stream = calloc(1, sizeof(*stream));

	if (stream) {
		stream->file = file;
		stream->role = role;
		stream->packet = packet;
		stream->fd = -1;
		stream->member = -1;
		stream->write_fd = -1;
		stream->both = -1;
		stream->keeper = -1;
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
	const char *own_id;		  /* Only for a member */
	char role;			  /* Only for a pipe */
	int dir;			  /* Not for a server */
	int fd;				  /* The socket of a client, or the file of a pipe that was found */
	bool found;			  /* Only for a client */
	char id[OCRE_VFS_BUS_ID_LEN + 1]; /* Of a pipe that was found */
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

static const char *get_id(const struct ocre_vfs_stream *member)
{
	return member->path + strlen(member->path) - OCRE_VFS_BUS_ID_LEN;
}

static const char *hidden_name(char *name, const char *id, const char *suffix)
{
	snprintf(name, HIDDEN_NAME_SIZE, ".%s%s", id, suffix);

	return name;
}

static int become_member(struct ocre_vfs_stream *stream, const char *directory, const char *name, char role)
{
	const size_t size = strlen(directory) + 1 + HIDDEN_NAME_SIZE;

	stream->hidden_path = malloc(size);
	if (!stream->hidden_path) {
		return -ENOMEM;
	}

	int rc = ocre_vfs_bus_join(directory, name, role, &stream->path);

	if (rc < 0) {
		free(stream->hidden_path);
		stream->hidden_path = NULL;
		stream->path = NULL;
		return rc;
	}

	stream->member = rc;
	snprintf(stream->hidden_path, size, "%s/.%s", directory, get_id(stream));

	return 0;
}

static void leave_bus(struct ocre_vfs_stream *stream)
{
	/* The other files are the first ones: without the one of the member, nobody would remove them */

	unlink(stream->hidden_path);

	if (stream->role == OCRE_VFS_STREAM_PIPE) {
		strcat(stream->hidden_path, OCRE_VFS_BUS_BACK);
		unlink(stream->hidden_path);
	}

	free(stream->hidden_path);
	ocre_vfs_bus_leave(stream->member, stream->path);
	stream->hidden_path = NULL;
	stream->path = NULL;
	stream->member = -1;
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

static int open_server(struct ocre_vfs_stream *stream, const char *directory, const char *name)
{
	int rc = become_member(stream, directory, name, ROLE_SERVER);

	if (!rc) {
		rc = new_socket(stream->packet);
	}

	if (rc < 0) {
		return rc;
	}

	stream->fd = rc;

	return listen_as_member(stream, directory, name);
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

static int open_client(struct ocre_vfs_stream *stream, const char *directory, const char *name)
{
	int rc = connect_by_name(directory, name, stream->packet);

	if (rc < 0) {
		return rc;
	}

	stream->fd = rc;

	return 0;
}

/* Pipes */

static int lock_place(int fd)
{
	struct flock place = {.l_type = F_WRLCK, .l_whence = SEEK_SET};

	return fcntl(fd, F_OFD_SETLK, &place) ? -errno : 0;
}

/* The first side sees this through its own descriptor. It stays, so nobody takes the place of a second side that is not
 * there anymore. */

static bool is_joined(int member)
{
	struct stat st;

	return !fstat(member, &st) && (st.st_mode & JOINED);
}

static bool is_pipe(void *arg, const char *name, char role)
{
	const struct search *search = arg;

	return (role == ROLE_PIPE || role == ROLE_PACKET_PIPE) && !strcmp(name, search->name);
}

/* Returns 1 for a pipe that waits for its second side. Then search has its ID, and a descriptor of its file. */

static int find_pipe(void *arg, const char *name, char role, const char *id, int fd)
{
	struct search *search = arg;

	if (!strcmp(id, search->own_id)) {
		return 0;
	}

	if (is_joined(fd)) {
		/* If the second side is not there anymore, only the first one still reads what is left. This does not
		 * concern the new pipe. */

		int rc = lock_place(fd);

		return rc == -EAGAIN || rc == -EACCES ? -EBUSY : rc;
	}

	char fifo[HIDDEN_NAME_SIZE];

	/* This one is the last one that is created. If it is missing, the other one also looks for a pipe now. */

	if (faccessat(search->dir, hidden_name(fifo, id, OCRE_VFS_BUS_BACK), F_OK, 0)) {
		return 0;
	}

	if (role != search->role) {
		return -EPROTOTYPE;
	}

	search->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	if (search->fd < 0) {
		return -errno;
	}

	strcpy(search->id, id);

	return 1;
}

static int open_fifo(int dir, const char *id, const char *suffix, int flags)
{
	char name[HIDDEN_NAME_SIZE];
	int fd = openat(dir, hidden_name(name, id, suffix), flags | O_NONBLOCK | O_CLOEXEC);

	if (fd < 0) {
		return -errno;
	}

	return fd;
}

/* What the first side writes has to stay there until the second one comes. So it also has the end for reading open. */

static int create_pipe(struct ocre_vfs_stream *stream, int dir)
{
	const char *id = get_id(stream);
	char name[HIDDEN_NAME_SIZE];

	if (mkfifoat(dir, hidden_name(name, id, ""), 0600) ||
	    mkfifoat(dir, hidden_name(name, id, OCRE_VFS_BUS_BACK), 0600)) {
		return -errno;
	}

	stream->first = true;

	if (stream->file->flags & OCRE_VFS_READ) {
		stream->fd = open_fifo(dir, id, OCRE_VFS_BUS_BACK, O_RDONLY);
		if (stream->fd < 0) {
			return stream->fd;
		}
	}

	if (stream->file->flags & OCRE_VFS_WRITE) {
		stream->write_fd = open_fifo(dir, id, "", O_RDWR);
		if (stream->write_fd < 0) {
			return stream->write_fd;
		}
	}

	return 0;
}

/* A FIFO only says that nobody writes to it anymore if somebody did it since it was opened for reading. So each
 * direction is opened for writing once, also if nobody is going to write. */

static int join_pipe(struct ocre_vfs_stream *stream, int dir, const char *id, int member)
{
	const int flags = stream->file->flags;
	int rc = lock_place(member);

	if (rc) {
		return rc;
	}

	if (flags & OCRE_VFS_READ) {
		stream->fd = open_fifo(dir, id, "", O_RDONLY);
		if (stream->fd < 0) {
			return stream->fd;
		}

		rc = open_fifo(dir, id, "", O_WRONLY);
		if (rc < 0) {
			return rc;
		}

		close(rc);
	}

	/* -ENXIO: the first side does not read */

	const int back = open_fifo(dir, id, OCRE_VFS_BUS_BACK, O_WRONLY);
	if (back < 0 && back != -ENXIO) {
		return back;
	}

	const bool writes = back >= 0 && (flags & OCRE_VFS_WRITE);

	if (writes) {
		stream->write_fd = back;
	}

	/* If the first side is ending now, it has already left the bus. Then its data can be lost. From now on, the
	 * first side takes the end of the data as the end of the pipe.
	 */

	if (!flock(member, LOCK_SH | LOCK_NB)) {
		rc = -ENOENT;
	} else {
		rc = fchmod(member, 0600 | JOINED) ? -errno : 0;
	}

	/* A side that does not write closes this end only after the mark. Before it, the first side would take the
	 * end of the data for a second side that gave up, and wait for another one.
	 */

	if (back >= 0 && !writes) {
		close(back);
	}

	return rc;
}

/* Somebody can still wait for this descriptor. Then ocre_vfs_notify() has to be called after this. */

static void close_end(struct ocre_vfs_stream *stream, int *fd)
{
	ocre_vfs_unwatch(stream->file);

	/* It has the old descriptor */

	if (stream->both >= 0) {
		close(stream->both);
		stream->both = -1;
	}

	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

/* The two sides have to find each other, also if they start at the same time. So only one of them looks at once: it has
 * a lock on the directory. */

static int open_pipe(struct ocre_vfs_stream *stream, const char *directory, const char *name)
{
	const char role = stream->packet ? ROLE_PACKET_PIPE : ROLE_PIPE;
	int rc = stream->path ? 0 : become_member(stream, directory, name, role);

	if (rc) {
		return rc;
	}

	int dir = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dir < 0) {
		return -errno;
	}

	if (flock(dir, LOCK_EX | LOCK_NB)) {
		rc = errno == EWOULDBLOCK ? -EAGAIN : -errno;
		close(dir);
		return rc;
	}

	struct search search = {.name = name, .own_id = get_id(stream), .role = role, .dir = dir, .fd = -1};

	rc = ocre_vfs_bus_for_each(directory, find_pipe, is_pipe, &search);

	if (!rc) {
		rc = create_pipe(stream, dir);
	} else if (rc > 0) {
		rc = join_pipe(stream, dir, search.id, search.fd);

		if (rc) {
			close(search.fd);
			close_end(stream, &stream->fd);
			close_end(stream, &stream->write_fd);

			/* It was there a moment ago. Look for another one, or create it. */

			rc = rc == -ENOENT ? -EAGAIN : rc;
		} else {
			leave_bus(stream);
			stream->member = search.fd;
		}
	}

	close(dir);

	return rc;
}

/* Another descriptor for the same FIFO, with other flags */

static int open_again(int fd, int flags)
{
	char path[32];

	snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);

	int new_fd = open(path, flags | O_NONBLOCK | O_CLOEXEC);
	if (new_fd < 0) {
		return -errno;
	}

	return new_fd;
}

/* The first side has to notice that the second one came. After this, it does not need its end for reading anymore, and
 * without it, it notices when the second one leaves. */

static void look_for_second(struct ocre_vfs_stream *stream)
{
	if (!stream->first || stream->joined || !is_joined(stream->member)) {
		return;
	}

	if (stream->write_fd >= 0) {
		int fd = open_again(stream->write_fd, O_WRONLY);

		if (fd < 0 && fd != -ENXIO) {
			/* There are too many open files. Try again the next time. */

			return;
		}

		close_end(stream, &stream->write_fd);
		stream->write_fd = fd < 0 ? -1 : fd;
	}

	if (stream->keeper >= 0) {
		close(stream->keeper);
		stream->keeper = -1;
	}

	stream->joined = true;
	ocre_vfs_notify(stream->file);
}

static ssize_t read_fifo(const struct ocre_vfs_stream *stream, void *buffer, size_t size)
{
	ssize_t rc = read(stream->fd, buffer, size);

	if (rc < 0) {
		return -errno;
	}

	/* Without the second side, there is no end */

	return !rc && stream->first && !stream->joined ? -EAGAIN : rc;
}

/* Before each packet, there is its size. Both are written at once, so they are never mixed or incomplete. */

static ssize_t read_pipe(struct ocre_vfs_stream *stream, void *buffer, size_t size)
{
	look_for_second(stream);

	if (stream->fd < 0) {
		return 0;
	}

	if (!stream->packet) {
		return read_fifo(stream, buffer, size);
	}

	if (!stream->next_size) {
		ssize_t rc = read_fifo(stream, &stream->next_size, sizeof(stream->next_size));

		if (rc <= 0) {
			return rc;
		}
	}

	if (stream->next_size > size) {
		return -EMSGSIZE;
	}

	ssize_t rc = read_fifo(stream, buffer, stream->next_size);

	if (rc > 0) {
		stream->next_size = 0;
	}

	return rc;
}

/* The signal SIGPIPE is blocked in the threads of the containers */

static ssize_t write_pipe(struct ocre_vfs_stream *stream, const void *buffer, size_t size)
{
	packet_size_t packet_size = (packet_size_t)size;
	const struct iovec packet[] = {
		{.iov_base = &packet_size, .iov_len = sizeof(packet_size)},
		{.iov_base = (void *)buffer, .iov_len = size},
	};

	look_for_second(stream);

	if (stream->write_fd < 0) {
		return -EPIPE;
	}

	ssize_t written = stream->packet ? writev(stream->write_fd, packet, 2) : write(stream->write_fd, buffer, size);

	if (written < 0) {
		return -errno;
	}

	return stream->packet ? (ssize_t)size : written;
}

/* A file can only watch one descriptor. This one is ready if one of the two ends is. */

static void watch_both(struct ocre_vfs_stream *stream, int64_t *timeout)
{
	struct epoll_event in = {.events = EPOLLIN};
	struct epoll_event out = {.events = EPOLLOUT};

	if (stream->both < 0) {
		stream->both = epoll_create1(EPOLL_CLOEXEC);

		if (stream->both >= 0 && (epoll_ctl(stream->both, EPOLL_CTL_ADD, stream->fd, &in) ||
					  epoll_ctl(stream->both, EPOLL_CTL_ADD, stream->write_fd, &out))) {
			close(stream->both);
			stream->both = -1;
		}
	}

	if (stream->both >= 0) {
		ocre_vfs_watch(stream->file, stream->both, OCRE_VFS_READ, timeout);
	} else {
		*timeout = FIRST_RETRY_NS;
	}
}

static int poll_pipe(struct ocre_vfs_stream *stream, int64_t *timeout)
{
	look_for_second(stream);

	struct pollfd fds[] = {{.fd = stream->fd, .events = POLLIN}, {.fd = stream->write_fd, .events = POLLOUT}};
	bool in_ended = stream->fd < 0;
	bool out_ended = stream->write_fd < 0;
	int events = 0;

	if (poll(fds, 2, 0) > 0) {
		events = ((fds[0].revents & POLLIN) ? OCRE_VFS_READ : 0) |
			 ((fds[1].revents & POLLOUT) ? OCRE_VFS_WRITE : 0);
		out_ended = out_ended || (fds[1].revents & POLLERR);

		if (!(fds[0].revents & POLLHUP)) {
			/* Somebody can still write */
		} else if (stream->joined || !stream->first) {
			in_ended = true;
		} else if (is_joined(stream->member)) {
			/* The second side can have come and gone since the start of this function. It sets its mark
			 * before it closes its end. But the end can also be the one of another side that gave up, just
			 * before the second side came. So ask again.
			 */

			poll(fds, 1, 0);
			in_ended = fds[0].revents & POLLHUP;
			events |= (fds[0].revents & POLLIN) ? OCRE_VFS_READ : 0;
		} else {
			/* The other side ended while it opened the pipe. A new descriptor forgets it. */

			int fd = open_again(stream->fd, O_RDONLY);

			if (fd >= 0) {
				close_end(stream, &stream->fd);
				stream->fd = fd;
				ocre_vfs_notify(stream->file);
			}
		}
	}

	events |= (stream->next_size || in_ended ? OCRE_VFS_READ : 0) | (out_ended ? OCRE_VFS_WRITE : 0) |
		  (in_ended && out_ended ? OCRE_VFS_HANGUP : 0);

	if (!(events & (OCRE_VFS_READ | OCRE_VFS_WRITE))) {
		watch_both(stream, timeout);
	} else if (!(events & OCRE_VFS_READ)) {
		ocre_vfs_watch(stream->file, stream->fd, OCRE_VFS_READ, timeout);
	} else if (!(events & OCRE_VFS_WRITE)) {
		ocre_vfs_watch(stream->file, stream->write_fd, OCRE_VFS_WRITE, timeout);
	}

	/* The pipe is full, and the second side is not there. It can come and not read anything. The kernel does not
	 * tell this, because the first side still has both ends. */

	if (stream->first && !stream->joined && !(events & OCRE_VFS_WRITE) && *timeout > LONGEST_WAIT_NS) {
		*timeout = LONGEST_WAIT_NS;
	}

	return events;
}

static int shutdown_pipe(struct ocre_vfs_stream *stream, int how)
{
	look_for_second(stream);

	if ((how & OCRE_VFS_WRITE) && stream->write_fd >= 0) {
		if (stream->first && !stream->joined) {
			/* Keep the data for the second side */

			int fd = open_again(stream->write_fd, O_RDONLY);

			if (fd < 0) {
				return fd;
			}

			stream->keeper = fd;
		}

		close_end(stream, &stream->write_fd);
	}

	if (how & OCRE_VFS_READ) {
		close_end(stream, &stream->fd);
		stream->next_size = 0;
	}

	ocre_vfs_notify(stream->file);

	return 0;
}

int ocre_vfs_stream_open(const char *directory, const char *name, enum ocre_vfs_stream_role role, bool packet,
			 struct ocre_vfs_file *file, struct ocre_vfs_stream **stream)
{
	if (!*stream) {
		*stream = new_stream(file, role, packet);
		if (!*stream) {
			return -ENOMEM;
		}
	}

	struct ocre_vfs_stream *new = *stream;
	const int64_t now = ocre_vfs_now();
	int rc = -EAGAIN;

	if (now < new->retry_at) {
		return rc;
	}

	switch (role) {
		case OCRE_VFS_STREAM_SERVER:
			rc = open_server(new, directory, name);
			break;
		case OCRE_VFS_STREAM_CLIENT:
			rc = open_client(new, directory, name);
			break;
		case OCRE_VFS_STREAM_PIPE:
			rc = open_pipe(new, directory, name);
			break;
	}

	if (rc == -EAGAIN) {
		new->retry_wait = new->retry_wait ? new->retry_wait * 2 : FIRST_RETRY_NS;

		if (new->retry_wait > LONGEST_WAIT_NS) {
			new->retry_wait = LONGEST_WAIT_NS;
		}

		new->retry_at = now + new->retry_wait;
	}

	new->is_open = !rc;

	return rc;
}

int ocre_vfs_stream_accept(struct ocre_vfs_stream *server, struct ocre_vfs_file *file, struct ocre_vfs_stream **stream)
{
	struct ocre_vfs_stream *client = new_stream(file, OCRE_VFS_STREAM_CLIENT, server->packet);

	if (!client) {
		return -ENOMEM;
	}

	client->fd = accept4(server->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
	if (client->fd < 0) {
		int rc = -errno;

		free(client);
		return rc;
	}

	client->is_open = true;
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
	if (stream->role == OCRE_VFS_STREAM_PIPE) {
		return read_pipe(stream, buffer, size);
	}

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
	if (stream->role == OCRE_VFS_STREAM_PIPE) {
		return write_pipe(stream, buffer, size);
	}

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

/* After the end of this direction, a write fails at once. But poll() of the kernel only looks at the buffer. Writing
 * nothing tells it. With packets, this would be an empty packet, so there it is not known if the other side ended it.
 */

static bool is_write_ended(const struct ocre_vfs_stream *stream)
{
	return stream->write_ended ||
	       (!stream->packet && send(stream->fd, "", 0, MSG_DONTWAIT | MSG_NOSIGNAL) < 0 && errno == EPIPE);
}

int ocre_vfs_stream_poll(struct ocre_vfs_stream *stream, int64_t *timeout)
{
	const bool listening = stream->role == OCRE_VFS_STREAM_SERVER;

	if (!stream->is_open) {
		const int64_t left = stream->retry_at - ocre_vfs_now();

		*timeout = left > 0 ? left : 0;
		return 0;
	}

	if (stream->role == OCRE_VFS_STREAM_PIPE) {
		return poll_pipe(stream, timeout);
	}

	struct pollfd pfd = {.fd = stream->fd, .events = listening ? POLLIN : POLLIN | POLLOUT};
	const int events = poll(&pfd, 1, 0) > 0 ? pfd.revents : 0;

	if (events & (POLLERR | POLLHUP | POLLNVAL)) {
		return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}

	const bool can_write = !listening && ((events & POLLOUT) || is_write_ended(stream));
	const int result = ((events & POLLIN) ? OCRE_VFS_READ : 0) | (can_write ? OCRE_VFS_WRITE : 0);
	const int missing = (listening ? OCRE_VFS_READ : OCRE_VFS_READ | OCRE_VFS_WRITE) & ~result;

	if (missing) {
		ocre_vfs_watch(stream->file, stream->fd, missing, timeout);
	}

	/* The kernel does not tell it if the other side ends this direction now */

	if ((missing & OCRE_VFS_WRITE) && *timeout > LONGEST_WAIT_NS) {
		*timeout = LONGEST_WAIT_NS;
	}

	return result;
}

int ocre_vfs_stream_shutdown(struct ocre_vfs_stream *stream, int how)
{
	if (stream->role == OCRE_VFS_STREAM_PIPE) {
		return shutdown_pipe(stream, how);
	}

	int rc = shutdown(stream->fd, how == OCRE_VFS_READ ? SHUT_RD : how == OCRE_VFS_WRITE ? SHUT_WR : SHUT_RDWR);

	if (rc) {
		return -errno;
	}

	stream->write_ended = stream->write_ended || (how & OCRE_VFS_WRITE);
	ocre_vfs_notify(stream->file);

	return 0;
}

void ocre_vfs_stream_close(struct ocre_vfs_stream *stream)
{
	/* This is the first step, so if somebody joins this pipe before, the data is still there */

	if (stream->path) {
		leave_bus(stream);
	} else if (stream->member >= 0) {
		close(stream->member);
	}

	close_end(stream, &stream->fd);
	close_end(stream, &stream->write_fd);

	if (stream->keeper >= 0) {
		close(stream->keeper);
	}

	free(stream);
}
