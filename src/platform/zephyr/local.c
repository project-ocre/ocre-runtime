/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/fdtable.h>

#include <ocre/platform/access.h>
#include <ocre/platform/local.h>
#include <ocre/platform/peer.h>
#include <ocre/platform/stream.h>

/*
 * The client and the server are in the same firmware, so a connection is only a structure in the memory. Zephyr also
 * has socketpair(), but both of its ends wait forever if one is closed while the other one is written to or closed. It
 * also cannot tell that the other end was closed if there is nothing to read. For the same reasons, this also has the
 * pipes for the streams of a client in the network.
 */

/* How much can wait in each direction of a connection */
#define BUFFER_SIZE	 256

/* How often to look if there is something to read where this is not possible with poll() */
#define WAIT_INTERVAL_MS 50

struct end {
	struct connection *connection;
	atomic_t count; /* How many file descriptors it has. Only the ends of a pipe can have several. */
	struct end *other;
	bool closed;
	bool nonblocking;
	bool wanted; /* Somebody has tried to read from it, or has waited for something to read */

	/* What it can read. The size is 0 for the end of a pipe that is only for writing. */
	uint8_t *buffer;
	size_t size;
	size_t start;
	size_t len;

	/* These have a signal while this is true: there is something to read, there is room to write, and the other end
	 * was closed. The first two are also true after this, because then nobody has to wait anymore.
	 */
	struct k_poll_signal readable;
	struct k_poll_signal writable;
	struct k_poll_signal hung_up;
};

struct connection {
	struct k_mutex mutex;
	struct k_condvar changed;
	struct end client;
	struct end server;
	struct connection *next; /* While it waits for the server */

	/* The files of the client. They are never closed here, because they belong to it. So the server gets others,
	 * which only work until the client closes the connection. The mutex is held while one of them is used.
	 */
	struct k_mutex files_mutex;
	bool files_revoked;
	int files[OCRE_PLATFORM_LOCAL_FILES];
	size_t files_count;

	/* If one of them is the end of a pipe, the server gets the end itself. Then the client can close its own file
	 * descriptor. Otherwise NULL.
	 */
	struct end *pipes[OCRE_PLATFORM_LOCAL_FILES];

	atomic_t references; /* The two ends, and the files of the server */

	uint8_t buffers[]; /* Of both ends */
};

/* What the server uses instead of a file of the client */
struct borrowed {
	struct connection *connection;
	int fd;
};

static K_MUTEX_DEFINE(listener_mutex);
static struct k_poll_signal new_client = K_POLL_SIGNAL_INITIALIZER(new_client);
static struct connection *waiting;
static bool listening;

static int connection_close(void *obj);

static void release(struct connection *connection)
{
	if (atomic_dec(&connection->references) == 1) {
		/* The server did not receive these */

		for (size_t i = 0; i < ARRAY_SIZE(connection->pipes); i++) {
			if (connection->pipes[i]) {
				connection_close(connection->pipes[i]);
			}
		}

		free(connection);
	}
}

static void set_signal(struct k_poll_signal *signal, bool value)
{
	if (value) {
		k_poll_signal_raise(signal, 0);
	} else {
		k_poll_signal_reset(signal);
	}
}

/* If nobody can write there, who tries it must not wait */
static bool is_full(const struct end *end)
{
	return end->size && end->len == end->size;
}

/* The mutex must be locked */
static void update(struct connection *connection)
{
	struct end *const ends[] = {&connection->client, &connection->server};

	for (size_t i = 0; i < ARRAY_SIZE(ends); i++) {
		struct end *end = ends[i];

		if (!end->closed) {
			set_signal(&end->readable, end->len || end->other->closed);
			set_signal(&end->writable, !is_full(end->other) || end->other->closed);
			set_signal(&end->hung_up, end->other->closed);
		}
	}

	k_condvar_broadcast(&connection->changed);
}

static ssize_t read_end(struct end *end, void *data, size_t size, bool wait)
{
	ssize_t ret;
	struct connection *connection = end->connection;

	k_mutex_lock(&connection->mutex, K_FOREVER);

	end->wanted = true;

	while (size && !end->len && !end->other->closed && wait) {
		k_condvar_wait(&connection->changed, &connection->mutex, K_FOREVER);
	}

	if (end->len) {
		/* If it goes on at the beginning of the buffer, that is for the next time */

		const size_t count = MIN(MIN(size, end->len), end->size - end->start);

		memcpy(data, &end->buffer[end->start], count);
		end->start = (end->start + count) % end->size;
		end->len -= count;
		ret = count;
		update(connection);
	} else if (!size || end->other->closed) {
		ret = 0;
	} else {
		errno = EAGAIN;
		ret = -1;
	}

	k_mutex_unlock(&connection->mutex);

	return ret;
}

static ssize_t write_end(struct end *end, const void *data, size_t size, bool wait)
{
	ssize_t ret;
	struct end *other = end->other;
	struct connection *connection = end->connection;

	k_mutex_lock(&connection->mutex, K_FOREVER);

	while (size && is_full(other) && !other->closed && wait) {
		k_condvar_wait(&connection->changed, &connection->mutex, K_FOREVER);
	}

	if (!other->size) {
		errno = EBADF;
		ret = -1;
	} else if (other->closed) {
		errno = EPIPE;
		ret = -1;
	} else if (size && is_full(other)) {
		errno = EAGAIN;
		ret = -1;
	} else {
		const size_t first = (other->start + other->len) % other->size;
		const size_t count = MIN(MIN(size, other->size - other->len), other->size - first);

		memcpy(&other->buffer[first], data, count);
		other->len += count;
		ret = count;
		update(connection);
	}

	k_mutex_unlock(&connection->mutex);

	return ret;
}

static ssize_t connection_read(void *obj, void *data, size_t size)
{
	struct end *end = obj;

	return read_end(end, data, size, !end->nonblocking);
}

static ssize_t connection_write(void *obj, const void *data, size_t size)
{
	struct end *end = obj;

	return write_end(end, data, size, !end->nonblocking);
}

static ssize_t connection_recvfrom(void *obj, void *data, size_t size, int flags, struct net_sockaddr *address,
				   net_socklen_t *address_len)
{
	struct end *end = obj;

	ARG_UNUSED(address);

	if (address_len) {
		*address_len = 0;
	}

	return read_end(end, data, size, !end->nonblocking && !(flags & ZSOCK_MSG_DONTWAIT));
}

static ssize_t connection_sendto(void *obj, const void *data, size_t size, int flags,
				 const struct net_sockaddr *address, net_socklen_t address_len)
{
	struct end *end = obj;

	ARG_UNUSED(address);
	ARG_UNUSED(address_len);

	return write_end(end, data, size, !end->nonblocking && !(flags & ZSOCK_MSG_DONTWAIT));
}

static int connection_close(void *obj)
{
	struct end *end = obj;
	struct connection *connection = end->connection;

	if (atomic_dec(&end->count) > 1) {
		return 0;
	}

	if (end == &connection->client) {
		/* If the server uses one of the files now, this waits until it has finished */

		k_mutex_lock(&connection->files_mutex, K_FOREVER);
		connection->files_revoked = true;
		k_mutex_unlock(&connection->files_mutex);
	}

	k_mutex_lock(&connection->mutex, K_FOREVER);
	end->closed = true;
	update(connection);
	k_mutex_unlock(&connection->mutex);

	release(connection);

	return 0;
}

static int add_event(struct k_poll_signal *signal, struct k_poll_event **event, const struct k_poll_event *end)
{
	if (*event == end) {
		return -ENOMEM;
	}

	k_poll_event_init(*event, K_POLL_TYPE_SIGNAL, K_POLL_MODE_NOTIFY_ONLY, signal);
	(*event)++;

	return 0;
}

static int connection_poll_prepare(struct end *end, const struct zsock_pollfd *pfd, struct k_poll_event **event,
				   const struct k_poll_event *last)
{
	int rc = 0;

	if (pfd->events & ZSOCK_POLLIN) {
		k_mutex_lock(&end->connection->mutex, K_FOREVER);
		end->wanted = true;
		k_mutex_unlock(&end->connection->mutex);

		rc = add_event(&end->readable, event, last);
	}

	if (!rc && (pfd->events & ZSOCK_POLLOUT)) {
		rc = add_event(&end->writable, event, last);
	}

	return rc || (pfd->events & (ZSOCK_POLLIN | ZSOCK_POLLOUT)) ? rc : add_event(&end->hung_up, event, last);
}

static int connection_poll_update(struct end *end, struct zsock_pollfd *pfd, struct k_poll_event **event)
{
	const bool in = pfd->events & ZSOCK_POLLIN;
	const bool out = pfd->events & ZSOCK_POLLOUT;

	*event += in + out + (!in && !out);

	k_mutex_lock(&end->connection->mutex, K_FOREVER);

	if (in && (end->len || end->other->closed)) {
		pfd->revents |= ZSOCK_POLLIN;
	}

	if (out && !is_full(end->other) && !end->other->closed) {
		pfd->revents |= ZSOCK_POLLOUT;
	}

	if (end->other->closed) {
		pfd->revents |= ZSOCK_POLLHUP;
	}

	k_mutex_unlock(&end->connection->mutex);

	return 0;
}

static int connection_ioctl(void *obj, unsigned int request, va_list args)
{
	struct end *end = obj;

	switch (request) {
		case ZFD_IOCTL_POLL_PREPARE: {
			const struct zsock_pollfd *pfd = va_arg(args, struct zsock_pollfd *);
			struct k_poll_event **event = va_arg(args, struct k_poll_event **);

			return connection_poll_prepare(end, pfd, event, va_arg(args, struct k_poll_event *));
		}

		case ZFD_IOCTL_POLL_UPDATE: {
			struct zsock_pollfd *pfd = va_arg(args, struct zsock_pollfd *);

			return connection_poll_update(end, pfd, va_arg(args, struct k_poll_event **));
		}

		case ZVFS_F_GETFL:
			return ZVFS_O_RDWR | (end->nonblocking ? ZVFS_O_NONBLOCK : 0);

		case ZVFS_F_SETFL:
			end->nonblocking = va_arg(args, int) & ZVFS_O_NONBLOCK;
			return 0;

		default:
			errno = EOPNOTSUPP;
			return -1;
	}
}

static const struct socket_op_vtable connection_vtable = {
	.fd_vtable =
		{
			.read = connection_read,
			.write = connection_write,
			.close = connection_close,
			.ioctl = connection_ioctl,
		},
	.sendto = connection_sendto,
	.recvfrom = connection_recvfrom,
};

static int listener_close(void *obj)
{
	ARG_UNUSED(obj);

	k_mutex_lock(&listener_mutex, K_FOREVER);

	listening = false;

	/* Nobody is going to accept these */

	while (waiting) {
		struct connection *connection = waiting;

		waiting = connection->next;
		connection_close(&connection->server);
	}

	k_poll_signal_reset(&new_client);
	k_mutex_unlock(&listener_mutex);

	return 0;
}

static int listener_ioctl(void *obj, unsigned int request, va_list args)
{
	ARG_UNUSED(obj);

	switch (request) {
		case ZFD_IOCTL_POLL_PREPARE: {
			(void)va_arg(args, struct zsock_pollfd *);
			struct k_poll_event **event = va_arg(args, struct k_poll_event **);

			return add_event(&new_client, event, va_arg(args, struct k_poll_event *));
		}

		case ZFD_IOCTL_POLL_UPDATE: {
			struct zsock_pollfd *pfd = va_arg(args, struct zsock_pollfd *);

			(*va_arg(args, struct k_poll_event **))++;

			k_mutex_lock(&listener_mutex, K_FOREVER);
			pfd->revents |= waiting ? pfd->events & ZSOCK_POLLIN : 0;
			k_mutex_unlock(&listener_mutex);

			return 0;
		}

		default:
			errno = EOPNOTSUPP;
			return -1;
	}
}

static const struct fd_op_vtable listener_vtable = {
	.close = listener_close,
	.ioctl = listener_ioctl,
};

int ocre_platform_local_listen(const char *path)
{
	ARG_UNUSED(path);

	k_mutex_lock(&listener_mutex, K_FOREVER);
	const bool used = listening;
	listening = true;
	k_mutex_unlock(&listener_mutex);

	if (used) {
		errno = EADDRINUSE;
		return -1;
	}

	const int fd = zvfs_reserve_fd();
	if (fd < 0) {
		k_mutex_lock(&listener_mutex, K_FOREVER);
		listening = false;
		k_mutex_unlock(&listener_mutex);
		return -1;
	}

	zvfs_finalize_fd(fd, &new_client, &listener_vtable);

	return fd;
}

int ocre_platform_local_accept(int listener)
{
	ARG_UNUSED(listener);

	const int fd = zvfs_reserve_fd();

	k_mutex_lock(&listener_mutex, K_FOREVER);

	struct connection *connection = waiting;

	if (connection) {
		waiting = connection->next;
	}

	if (!waiting) {
		k_poll_signal_reset(&new_client);
	}

	k_mutex_unlock(&listener_mutex);

	if (!connection) {
		if (fd >= 0) {
			zvfs_free_fd(fd);
		}

		errno = EAGAIN;
		return -1;
	}

	/* Without a file descriptor, the client has to know that nobody is going to answer */

	if (fd < 0) {
		connection_close(&connection->server);
		errno = ENFILE;
		return -1;
	}

	zvfs_finalize_fd(fd, &connection->server, &connection_vtable.fd_vtable);

	return fd;
}

/* The sizes are for what each of them can read */
static struct connection *create_connection(size_t client_size, size_t server_size)
{
	struct connection *connection = calloc(1, sizeof(*connection) + client_size + server_size);
	if (!connection) {
		errno = ENOMEM;
		return NULL;
	}

	struct end *const ends[] = {&connection->client, &connection->server};

	for (size_t i = 0; i < ARRAY_SIZE(ends); i++) {
		atomic_set(&ends[i]->count, 1);
		ends[i]->connection = connection;
		ends[i]->other = ends[1 - i];
		k_poll_signal_init(&ends[i]->readable);
		k_poll_signal_init(&ends[i]->writable);
		k_poll_signal_init(&ends[i]->hung_up);
	}

	connection->client.buffer = connection->buffers;
	connection->client.size = client_size;
	connection->server.buffer = connection->buffers + client_size;
	connection->server.size = server_size;

	k_mutex_init(&connection->mutex);
	k_mutex_init(&connection->files_mutex);
	k_condvar_init(&connection->changed);
	atomic_set(&connection->references, ARRAY_SIZE(ends));
	update(connection);

	return connection;
}

int ocre_platform_local_pipe(int ends[2], size_t size)
{
	struct connection *connection = create_connection(size, 0);
	if (!connection) {
		return -1;
	}

	ends[0] = zvfs_reserve_fd();
	ends[1] = zvfs_reserve_fd();

	if (ends[0] < 0 || ends[1] < 0) {
		for (int i = 0; i < 2; i++) {
			if (ends[i] >= 0) {
				zvfs_free_fd(ends[i]);
			}
		}

		free(connection);
		errno = ENFILE;
		return -1;
	}

	/* There are no signals to end a write() that waits */

	connection->server.nonblocking = true;

	zvfs_finalize_fd(ends[0], &connection->client, &connection_vtable.fd_vtable);
	zvfs_finalize_fd(ends[1], &connection->server, &connection_vtable.fd_vtable);

	return 0;
}

bool ocre_platform_local_is_wanted(int end)
{
	struct end *writer = zvfs_get_fd_obj(end, &connection_vtable.fd_vtable, EBADF);

	if (!writer) {
		return false;
	}

	k_mutex_lock(&writer->connection->mutex, K_FOREVER);

	const bool wanted = writer->other->wanted;

	k_mutex_unlock(&writer->connection->mutex);

	return wanted;
}

int ocre_platform_local_connect(const char *path)
{
	ARG_UNUSED(path);

	struct connection *connection = create_connection(BUFFER_SIZE, BUFFER_SIZE);
	if (!connection) {
		return -1;
	}

	const int fd = zvfs_reserve_fd();
	if (fd < 0) {
		free(connection);
		return -1;
	}

	k_mutex_lock(&listener_mutex, K_FOREVER);

	const bool found = listening;

	if (found) {
		struct connection **last = &waiting;

		while (*last) {
			last = &(*last)->next;
		}

		*last = connection;
		k_poll_signal_raise(&new_client, 0);
	}

	k_mutex_unlock(&listener_mutex);

	if (!found) {
		zvfs_free_fd(fd);
		free(connection);
		errno = ECONNREFUSED;
		return -1;
	}

	zvfs_finalize_fd(fd, &connection->client, &connection_vtable.fd_vtable);

	return fd;
}

int ocre_platform_local_send(int s, const void *data, size_t len, const int *fds, size_t fd_count)
{
	const char *next = data;
	struct end *end = zvfs_get_fd_obj(s, &connection_vtable.fd_vtable, EBADF);

	if (!end) {
		return -1;
	}

	if (fd_count > OCRE_PLATFORM_LOCAL_FILES) {
		errno = EINVAL;
		return -1;
	}

	/* Before the first byte, so that who receives it finds them */

	k_mutex_lock(&end->connection->mutex, K_FOREVER);

	for (size_t i = 0; i < fd_count; i++) {
		struct end *pipe = zvfs_get_fd_obj(fds[i], &connection_vtable.fd_vtable, EBADF);

		if (pipe) {
			atomic_inc(&pipe->count);
		}

		end->connection->files[i] = fds[i];
		end->connection->pipes[i] = pipe;
	}

	end->connection->files_count = fd_count;
	k_mutex_unlock(&end->connection->mutex);

	while (len) {
		const ssize_t n = write(s, next, len);
		if (n < 0) {
			return -1;
		}

		next += n;
		len -= n;
	}

	return 0;
}

bool ocre_platform_local_is_read(int s)
{
	struct end *end = zvfs_get_fd_obj(s, &connection_vtable.fd_vtable, EBADF);

	if (!end) {
		return false;
	}

	k_mutex_lock(&end->connection->mutex, K_FOREVER);

	const bool is_read = !end->other->len;

	k_mutex_unlock(&end->connection->mutex);

	return is_read;
}

static bool write_borrowed(void *arg, const void *data, size_t len)
{
	int error = 0;
	const char *next = data;
	const struct borrowed *borrowed = arg;

	k_mutex_lock(&borrowed->connection->files_mutex, K_FOREVER);

	/* If the client is gone, this throws the rest away */

	while (len && !borrowed->connection->files_revoked) {
		const ssize_t n = write(borrowed->fd, next, len);
		if (n <= 0) {
			/* If a file system is full, it takes nothing, and has no error for it */

			error = n ? errno : ENOSPC;
			break;
		}

		next += n;
		len -= n;
	}

	k_mutex_unlock(&borrowed->connection->files_mutex);

	errno = error;

	return !error;
}

static ssize_t read_borrowed(void *arg, void *data, size_t size)
{
	ssize_t len = -ECONNRESET;
	const struct borrowed *borrowed = arg;

	k_mutex_lock(&borrowed->connection->files_mutex, K_FOREVER);

	if (!borrowed->connection->files_revoked) {
		len = read(borrowed->fd, data, size);

		if (len <= 0) {
			len = !len ? OCRE_PLATFORM_STREAM_END : errno == EAGAIN ? 0 : -errno;
		}
	}

	k_mutex_unlock(&borrowed->connection->files_mutex);

	return len;
}

static void close_borrowed(void *arg)
{
	struct borrowed *borrowed = arg;

	release(borrowed->connection);
	free(borrowed);
}

/* The file descriptor takes the place of the one that the client had */
static int open_end(struct end *end)
{
	const int fd = zvfs_reserve_fd();

	if (fd < 0) {
		connection_close(end);
		return -1;
	}

	zvfs_finalize_fd(fd, end, &connection_vtable.fd_vtable);

	return fd;
}

static int borrow(struct connection *connection, int fd)
{
	struct borrowed *borrowed = malloc(sizeof(*borrowed));
	if (!borrowed) {
		errno = ENOMEM;
		return -1;
	}

	*borrowed = (struct borrowed){.connection = connection, .fd = fd};

	const struct ocre_platform_stream stream = {
		.write = write_borrowed,
		.read = read_borrowed,
		.close = close_borrowed,
		.arg = borrowed,
	};

	const int ret = ocre_platform_open_stream(&stream);
	if (ret < 0) {
		free(borrowed);
		return -1;
	}

	atomic_inc(&connection->references);

	return ret;
}

ssize_t ocre_platform_local_receive(int s, void *buffer, size_t size, int *fds, size_t *fd_count)
{
	int files[OCRE_PLATFORM_LOCAL_FILES];
	struct end *pipes[OCRE_PLATFORM_LOCAL_FILES];
	struct end *end = zvfs_get_fd_obj(s, &connection_vtable.fd_vtable, EBADF);

	if (!end) {
		return -1;
	}

	const ssize_t n = read(s, buffer, size);
	if (n <= 0) {
		return n;
	}

	struct connection *connection = end->connection;

	k_mutex_lock(&connection->mutex, K_FOREVER);

	const size_t count = connection->files_count;

	memcpy(files, connection->files, sizeof(files));
	memcpy(pipes, connection->pipes, sizeof(pipes));
	memset(connection->pipes, 0, sizeof(connection->pipes));
	connection->files_count = 0;

	k_mutex_unlock(&connection->mutex);

	int error = 0;

	for (size_t i = 0; i < count; i++) {
		if (*fd_count == OCRE_PLATFORM_LOCAL_FILES) {
			for (; i < count; i++) {
				if (pipes[i]) {
					connection_close(pipes[i]);
				}
			}

			errno = EPROTO;
			return -1;
		}

		fds[*fd_count] = pipes[i] ? open_end(pipes[i]) : borrow(connection, files[i]);

		if (fds[*fd_count] >= 0) {
			(*fd_count)++;
		} else {
			/* Zephyr has other numbers for this */

			error = errno == ENOMEM ? ENOMEM : EMFILE;
		}
	}

	if (error) {
		errno = error;
		return -1;
	}

	return n;
}

void ocre_platform_local_discard(int fd)
{
	/* Nothing to do, because this begins when the client closes the connection */

	ARG_UNUSED(fd);
}

int ocre_platform_wait(struct pollfd *pfds, size_t count, const sigset_t *mask)
{
	/* There are no signals here */

	ARG_UNUSED(mask);

	bool has_stream = false;

	for (size_t i = 0; i < count; i++) {
		has_stream = has_stream || ocre_platform_is_stream(pfds[i].fd);
	}

	for (;;) {
		int rc = poll(pfds, count, has_stream ? WAIT_INTERVAL_MS : -1);

		for (size_t i = 0; i < count && rc >= 0; i++) {
			char data[16];

			if ((pfds[i].events & POLLIN) && ocre_platform_is_stream(pfds[i].fd) &&
			    (read(pfds[i].fd, data, sizeof(data)) >= 0 || errno != EAGAIN)) {
				pfds[i].revents |= POLLIN;
				rc++;
			}
		}

		if (rc) {
			return rc;
		}
	}
}

static ssize_t read_nothing(void *arg, void *data, size_t size)
{
	ARG_UNUSED(arg);
	ARG_UNUSED(data);
	ARG_UNUSED(size);

	/* With 0, there would be nothing yet, and a container would wait forever */

	return OCRE_PLATFORM_STREAM_END;
}

static bool ignore(void *arg, const void *data, size_t len)
{
	ARG_UNUSED(arg);
	ARG_UNUSED(data);
	ARG_UNUSED(len);

	return true;
}

int ocre_platform_open_null(void)
{
	const struct ocre_platform_stream stream = {.write = ignore, .read = read_nothing};

	return ocre_platform_open_stream(&stream);
}

/* The other end is in the same firmware, so there is nothing to check */

int ocre_platform_check_peer(int socket, const char *system_path, struct ocre_error *error)
{
	ARG_UNUSED(socket);
	ARG_UNUSED(system_path);
	ARG_UNUSED(error);

	return 0;
}

char *ocre_platform_explain_access(const char *path)
{
	ARG_UNUSED(path);

	return NULL;
}

bool ocre_platform_is_private(int fd)
{
	ARG_UNUSED(fd);

	return true;
}
