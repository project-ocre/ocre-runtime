/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <sys/socket.h>
#include <unistd.h>

#include "../drivers.h"

/*
 * Each time that the file is opened, it is a new connection to the server of the options dst=HOST and port=PORT. What
 * is written is sent, and what is received can be read. When the server closes the connection, a read returns the end
 * of the file.
 */

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

struct tcp_mount {
	char *host;
	char port[6];

	/* All files have the same server, so one thread finds its address for all of them. It cannot be interrupted, so
	 * it goes on when they are closed. With only one, a container that opens and closes the file many times cannot
	 * use up the threads of the system. */

	bool thread_running;
	bool unmounted;
	struct connection *waiting; /* A list */
};

/* Of a server. They are freed with the last connection that uses them. */

struct addresses {
	unsigned int users;
	struct addrinfo *list;
};

/* Protects the last three members of the mounts, the users of the addresses, and a part of the connections */

static pthread_mutex_t mounts_lock = PTHREAD_MUTEX_INITIALIZER;

enum state {
	RESOLVING,
	CONNECTING,
	CONNECTED,
	FAILED,
};

struct connection {
	enum state state;
	int error;	       /* Negative errno value, for FAILED */
	int fd;		       /* -1 if there is no socket */
	struct addrinfo *next; /* The next address to try */

	/* Protected by mounts_lock while it is waiting for the thread */

	struct ocre_vfs_file *file;
	struct tcp_mount *mount;
	struct connection *next_waiting;
	bool waiting;
	int find_error;
	struct addresses *addresses;
};

static int tcp_mount(const struct ocre_vfs_options *options, void **mnt)
{
	const char *host = ocre_vfs_option(options, "dst");
	uint64_t port = 0;

	if (!host || !*host || ocre_vfs_option_number(options, "port", 1, 65535, &port) || !port) {
		return -EINVAL;
	}

	struct tcp_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->host = strdup(host);
	if (!mount->host) {
		free(mount);
		return -ENOMEM;
	}

	/* The number is valid, but it can have zeros in front of it */

	const char *text = ocre_vfs_option(options, "port");
	strncpy(mount->port, text + strspn(text, "0"), sizeof(mount->port) - 1);

	*mnt = mount;

	return 0;
}

static void free_mount(struct tcp_mount *mount)
{
	free(mount->host);
	free(mount);
}

static void tcp_unmount(void *mnt)
{
	struct tcp_mount *mount = mnt;

	pthread_mutex_lock(&mounts_lock);
	mount->unmounted = true;
	bool used = mount->thread_running;
	pthread_mutex_unlock(&mounts_lock);

	/* Otherwise, the thread does it */

	if (!used) {
		free_mount(mount);
	}
}

static void release_addresses(struct addresses *addresses)
{
	pthread_mutex_lock(&mounts_lock);
	bool last = !--addresses->users;
	pthread_mutex_unlock(&mounts_lock);

	if (last) {
		freeaddrinfo(addresses->list);
		free(addresses);
	}
}

/* The caller is the first user of the addresses */

static int find_addresses(const struct tcp_mount *mount, int flags, struct addresses **addresses)
{
	const struct addrinfo hints = {
		.ai_family = AF_UNSPEC,
		.ai_socktype = SOCK_STREAM,
		.ai_protocol = IPPROTO_TCP,
		.ai_flags = flags,
	};

	struct addrinfo *list = NULL;

	*addresses = NULL;

	switch (getaddrinfo(mount->host, mount->port, &hints, &list)) {
		case 0:
			break;
		case EAI_MEMORY:
			return -ENOMEM;
		default:
			return -EHOSTUNREACH;
	}

	*addresses = malloc(sizeof(**addresses));
	if (!*addresses) {
		freeaddrinfo(list);
		return -ENOMEM;
	}

	**addresses = (struct addresses){.users = 1, .list = list};

	return 0;
}

static void *resolve_thread(void *arg)
{
	struct tcp_mount *mount = arg;
	struct addresses *addresses;
	int error = find_addresses(mount, 0, &addresses);

	pthread_mutex_lock(&mounts_lock);

	while (mount->waiting) {
		struct connection *connection = mount->waiting;

		mount->waiting = connection->next_waiting;
		connection->waiting = false;
		connection->find_error = error;
		connection->addresses = addresses;
		if (addresses) {
			addresses->users++;
		}

		ocre_vfs_notify(connection->file);
	}

	mount->thread_running = false;
	bool unmounted = mount->unmounted;

	pthread_mutex_unlock(&mounts_lock);

	if (addresses) {
		release_addresses(addresses);
	}

	if (unmounted) {
		free_mount(mount);
	}

	return NULL;
}

/* Waits for the thread of the mount, and starts it if it is not running */

static int start_resolving(struct connection *connection)
{
	struct tcp_mount *mount = connection->mount;
	pthread_t thread;
	int rc = 0;

	pthread_mutex_lock(&mounts_lock);

	/* On Zephyr, the attributes would have to exist for as long as the thread, because they have its stack */

	if (!mount->thread_running) {
		if (pthread_create(&thread, NULL, resolve_thread, mount)) {
			/* Its error is usually EAGAIN, which would mean to wait */

			rc = -EMFILE;
		} else {
			pthread_detach(thread);
			mount->thread_running = true;
		}
	}

	if (!rc) {
		connection->waiting = true;
		connection->next_waiting = mount->waiting;
		mount->waiting = connection;
	}

	pthread_mutex_unlock(&mounts_lock);

	return rc;
}

static void stop_waiting(struct connection *connection)
{
	pthread_mutex_lock(&mounts_lock);

	if (connection->waiting) {
		struct connection **link = &connection->mount->waiting;

		while (*link != connection) {
			link = &(*link)->next_waiting;
		}

		*link = connection->next_waiting;
		connection->waiting = false;
	}

	pthread_mutex_unlock(&mounts_lock);
}

static void free_connection(struct connection *connection)
{
	stop_waiting(connection);

	if (connection->addresses) {
		release_addresses(connection->addresses);
	}

	free(connection);
}

static void close_socket(struct connection *connection)
{
	if (connection->fd >= 0) {
		ocre_vfs_unwatch(connection->file);
		close(connection->fd);
		connection->fd = -1;
	}
}

static void fail(struct connection *connection, int error)
{
	close_socket(connection);
	connection->state = FAILED;
	connection->error = error;
}

/* Tries the addresses until one starts to connect */

static void connect_next(struct connection *connection)
{
	int error = connection->error ? connection->error : -EHOSTUNREACH;

	close_socket(connection);

	while (connection->next) {
		const struct addrinfo *address = connection->next;

		connection->next = address->ai_next;
		connection->fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
		if (connection->fd < 0) {
			error = -errno;
			continue;
		}

		int flags = fcntl(connection->fd, F_GETFL, 0);

		if (flags >= 0 && !fcntl(connection->fd, F_SETFL, flags | O_NONBLOCK)) {
#ifdef FD_CLOEXEC
			fcntl(connection->fd, F_SETFD, FD_CLOEXEC);
#endif

			if (!connect(connection->fd, address->ai_addr, address->ai_addrlen)) {
				connection->state = CONNECTED;
				return;
			}

			if (errno == EINPROGRESS) {
				connection->state = CONNECTING;
				return;
			}
		}

		error = -errno;
		close_socket(connection);
	}

	fail(connection, error);
}

static int poll_socket(const struct connection *connection, short events)
{
	struct pollfd pfd = {.fd = connection->fd, .events = events};

	return poll(&pfd, 1, 0) > 0 ? pfd.revents : 0;
}

/* Continues with the connection as far as possible without waiting */

static void advance(struct connection *connection)
{
	if (connection->state == RESOLVING) {
		pthread_mutex_lock(&mounts_lock);
		bool waiting = connection->waiting;
		pthread_mutex_unlock(&mounts_lock);

		if (waiting) {
			return;
		}

		if (connection->find_error) {
			fail(connection, connection->find_error);
			return;
		}

		connection->next = connection->addresses->list;
		connect_next(connection);
	}

	while (connection->state == CONNECTING && poll_socket(connection, POLLOUT)) {
		int error = 0;
		socklen_t len = sizeof(error);

		if (getsockopt(connection->fd, SOL_SOCKET, SO_ERROR, &error, &len)) {
			error = errno;
		}

		if (!error) {
			connection->state = CONNECTED;
		} else {
			connection->error = -error;
			connect_next(connection);
		}
	}
}

/* 0 if it is connected, or what the functions of the driver have to return */

static int check_connection(struct connection *connection)
{
	advance(connection);

	switch (connection->state) {
		case CONNECTED:
			return 0;
		case FAILED:
			return connection->error;
		default:
			return -EAGAIN;
	}
}

static int tcp_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct tcp_mount *mount = mnt;
	struct connection *connection = file->data;

	if (connection) {
		return check_connection(connection);
	}

	connection = calloc(1, sizeof(*connection));
	if (!connection) {
		return -ENOMEM;
	}

	connection->fd = -1;
	connection->file = file;
	connection->mount = mount;

	int rc = 0;

	/* A number does not need the thread */

	if (find_addresses(mount, AI_NUMERICHOST, &connection->addresses)) {
		rc = start_resolving(connection);
	}

	if (!rc) {
		rc = check_connection(connection);
	}

	if (rc && rc != -EAGAIN) {
		close_socket(connection);
		free_connection(connection);
		return rc;
	}

	file->data = connection;

	return rc;
}

static void tcp_close(struct ocre_vfs_file *file)
{
	struct connection *connection = file->data;

	close_socket(connection);
	free_connection(connection);
}

static ssize_t tcp_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct connection *connection = file->data;
	int rc = check_connection(connection);

	if (rc) {
		return rc;
	}

	ssize_t received = recv(connection->fd, buffer, size, MSG_DONTWAIT);

	return received < 0 ? -errno : received;
}

static ssize_t tcp_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	struct connection *connection = file->data;
	int rc = check_connection(connection);

	if (rc) {
		return rc;
	}

	ssize_t sent = send(connection->fd, buffer, size, MSG_DONTWAIT | MSG_NOSIGNAL);

	return sent < 0 ? -errno : sent;
}

static int tcp_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct connection *connection = file->data;
	int result = 0;

	advance(connection);

	switch (connection->state) {
		case RESOLVING:
			return 0;
		case FAILED:
			return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
		case CONNECTING:
			ocre_vfs_watch(file, connection->fd, OCRE_VFS_WRITE, timeout);
			return 0;
		default:
			break;
	}

	int events = poll_socket(connection, POLLIN | POLLOUT);

	if (events & POLLIN) {
		result |= OCRE_VFS_READ;
	}

	if (events & POLLOUT) {
		result |= OCRE_VFS_WRITE;
	}

	if (events & (POLLERR | POLLHUP | POLLNVAL)) {
		return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}

	int missing = (OCRE_VFS_READ | OCRE_VFS_WRITE) & ~result;
	if (missing) {
		ocre_vfs_watch(file, connection->fd, missing, timeout);
	}

	return result;
}

static int tcp_shutdown(struct ocre_vfs_file *file, int how)
{
	struct connection *connection = file->data;

	if (connection->state != CONNECTED) {
		return -ENOTCONN;
	}

	if (!how) {
		return -EINVAL;
	}

	int rc = shutdown(connection->fd, how == OCRE_VFS_READ ? SHUT_RD : how == OCRE_VFS_WRITE ? SHUT_WR : SHUT_RDWR);

	return rc ? -errno : 0;
}

static int tcp_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	st->type = OCRE_VFS_SOCKET_STREAM;

	return *path ? -ENOTDIR : 0;
}

static const char *const tcp_options[] = {"dst", "port", NULL};

const struct ocre_vfs_driver ocre_vfs_tcp_client_driver = {
	.name = "tcp_client",
	.options = tcp_options,
	.mount = tcp_mount,
	.unmount = tcp_unmount,
	.open = tcp_open,
	.close = tcp_close,
	.read = tcp_read,
	.write = tcp_write,
	.poll = tcp_poll,
	.shutdown = tcp_shutdown,
	.stat = tcp_stat,
};
