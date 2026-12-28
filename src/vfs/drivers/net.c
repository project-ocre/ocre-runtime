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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/socket.h>

#include "../drivers.h"

LOG_MODULE_REGISTER(vfs_tcp, CONFIG_OCRE_LOG_LEVEL);

/*
 * TCP connections, with three drivers:
 *
 * - tcp_client: each time that the file is opened, it is a new connection to the server of the options dst=HOST and
 *   port=PORT. Without them, it is a directory, and the name of the file is HOST:PORT.
 * - tcp_server: the file is a server, and accept() gives a new file for each client.
 * - net: a directory with both of them, tcp/HOST:PORT and listen/PORT.
 *
 * What is written is sent, and what is received can be read. When the other side closes the connection, a read returns
 * the end of the file.
 */

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* A connection whose other side has disappeared ends after about two minutes. If not, a client that is gone would keep
 * its socket forever, and a read from a server that lost its power would never end.
 */

#define KEEP_ALIVE_IDLE	    60
#define KEEP_ALIVE_INTERVAL 10
#define KEEP_ALIVE_COUNT    6

/* Protects what is shared with the threads: a part of the mounts and of the connections, and the numbers of users */

static pthread_mutex_t shared_lock = PTHREAD_MUTEX_INITIALIZER;

/* A server to connect to. It is freed with its last user. */

struct target {
	unsigned int users;
	char port[6];
	char host[];
};

/* Of a target. They are freed with the last connection that uses them. */

struct addresses {
	unsigned int users;
	struct addrinfo *list;
};

enum layout {
	ONE_CLIENT, /* The file is a connection to the target */
	ANY_CLIENT, /* A directory with HOST:PORT */
	ONE_SERVER, /* The file is a server */
	WHOLE_NET,  /* A directory with tcp/HOST:PORT and listen/PORT */
};

struct tcp_mount {
	enum layout layout;
	struct target *target; /* Only for ONE_CLIENT */
	uint16_t port;	       /* Only for ONE_SERVER */
	char *interface;       /* NULL for all of them */
	unsigned int sockets;  /* Of the files that are open */

	/* One thread finds the addresses for all the files, one name after the other. It cannot be interrupted, so it
	 * goes on when they are closed. With only one, a container that opens and closes files many times cannot use up
	 * the threads of the system. */

	bool thread_running;
	bool unmounted;
	struct connection *waiting; /* A list. The first one is the next. */
};

enum state {
	RESOLVING,
	CONNECTING,
	CONNECTED,
	LISTENING,
	FAILED,
};

/* An open file: a connection, or a server */

struct connection {
	enum state state;
	int error;	       /* Negative errno value, for FAILED */
	int fd;		       /* -1 if there is no socket */
	struct addrinfo *next; /* The next address to try */
	struct tcp_mount *mount;
	struct target *target; /* NULL for a server and its clients */

	/* Protected by shared_lock while it is waiting for the thread */

	struct ocre_vfs_file *file;
	struct connection *next_waiting;
	bool waiting;
	int find_error;
	struct addresses *addresses;
};

/* Returns 0 if it is not a valid port */

static uint16_t parse_port(const char *text)
{
	unsigned int port = 0;

	for (const char *c = text; *c; c++) {
		if (*c < '0' || *c > '9' || (port = port * 10 + (*c - '0')) > 65535) {
			return 0;
		}
	}

	return port;
}

static struct target *create_target(const char *host, size_t len, uint16_t port)
{
	struct target *target = malloc(sizeof(*target) + len + 1);

	if (target) {
		target->users = 1;
		snprintf(target->port, sizeof(target->port), "%u", port);
		memcpy(target->host, host, len);
		target->host[len] = '\0';
	}

	return target;
}

static void release_target(struct target *target)
{
	pthread_mutex_lock(&shared_lock);
	bool last = !--target->users;
	pthread_mutex_unlock(&shared_lock);

	if (last) {
		free(target);
	}
}

/* Splits HOST:PORT. An address with ':' has to be between [ and ]. Returns false if it is not valid. */

static bool parse_target(const char *text, const char **host, size_t *len, uint16_t *port)
{
	const char *colon = strrchr(text, ':');

	*port = colon ? parse_port(colon + 1) : 0;
	if (!*port || strchr(text, '/')) {
		return false;
	}

	*host = text;
	*len = colon - text;

	if (*len > 1 && text[0] == '[' && colon[-1] == ']') {
		(*host)++;
		*len -= 2;
	} else if (memchr(text, ':', *len)) {
		return false;
	}

	return *len;
}

/* What a file is */

enum type {
	DIRECTORY,
	CLIENT,
	SERVER,
};

/* If it is not the one of the options, address is its own HOST:PORT or PORT, which is valid. Otherwise, it is NULL.
 * Returns a negative errno value if there is no such file. */

static int find_type(const struct tcp_mount *mount, const char *path, const char **address)
{
	const char *host;
	size_t len;
	uint16_t port;

	*address = NULL;

	switch (mount->layout) {
		case ONE_CLIENT:
			return *path ? -ENOTDIR : CLIENT;
		case ONE_SERVER:
			return *path ? -ENOTDIR : SERVER;
		case ANY_CLIENT:
			if (!*path) {
				return DIRECTORY;
			}
			break;
		default:
			if (!*path || !strcmp(path, "tcp") || !strcmp(path, "listen")) {
				return DIRECTORY;
			}

			if (!strncmp(path, "listen/", 7)) {
				*address = path + 7;
				return parse_port(*address) ? SERVER : -ENOENT;
			}

			if (strncmp(path, "tcp/", 4)) {
				return -ENOENT;
			}

			path += 4;
	}

	*address = path;

	return parse_target(path, &host, &len, &port) ? CLIENT : -ENOENT;
}

static void free_mount(struct tcp_mount *mount)
{
	if (mount->target) {
		release_target(mount->target);
	}

	free(mount->interface);
	free(mount);
}

/* The container is not created if the system cannot do it. But an interface can also appear later, for example if it is
 * for Wi-Fi or a VPN. */

static int check_interface(const char *name, struct ocre_error *error)
{
	int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (fd < 0) {
		fd = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
	}

	if (fd < 0) {
		const int saved_errno = errno;

		LOG_ERR("Failed to create a socket to check the interface '%s': errno=%d", name, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a socket to check the interface '%s': %s",
			       name, strerror(saved_errno));
		return -saved_errno;
	}

	int rc = ocre_platform_bind_to_interface(fd, name);

	close(fd);

	if (rc == -ENODEV) {
		LOG_WRN("There is no network interface '%s' now", name);
		return 0;
	}

	if (rc == -ENOTSUP) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The option 'interface' does not work on this system");
	} else if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to use the network interface '%s': %s", name,
			       strerror(-rc));
	}

	return rc;
}

/* The mount gets the target, also if this fails */

static int create_mount(const struct ocre_vfs_options *options, enum layout layout, struct target *target,
			uint16_t port, void **mnt, struct ocre_error *error)
{
	const char *interface = ocre_vfs_option(options, "interface");
	struct tcp_mount *mount = calloc(1, sizeof(*mount));

	if (!mount) {
		if (target) {
			release_target(target);
		}

		return -ENOMEM;
	}

	mount->layout = layout;
	mount->target = target;
	mount->port = port;

	int rc = 0;

	if (interface) {
		mount->interface = strdup(interface);

		if (!mount->interface) {
			rc = -ENOMEM;
		} else if (!*interface) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The option 'interface' needs a name");
			rc = -EINVAL;
		} else {
			rc = check_interface(interface, error);
		}
	}

	if (rc) {
		free_mount(mount);
		return rc;
	}

	*mnt = mount;

	return 0;
}

static int client_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *host = ocre_vfs_option(options, "dst");
	uint64_t port = 0;

	if (!host && !ocre_vfs_option(options, "port")) {
		return create_mount(options, ANY_CLIENT, NULL, 0, mnt, error);
	}

	if (ocre_vfs_option_number(options, "port", 1, 65535, &port, error)) {
		return -EINVAL;
	}

	if (!host || !*host || !port) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The options dst=HOST and port=PORT need each other");
		return -EINVAL;
	}

	struct target *target = create_target(host, strlen(host), port);

	return target ? create_mount(options, ONE_CLIENT, target, 0, mnt, error) : -ENOMEM;
}

static int server_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	uint64_t port = 0;

	if (ocre_vfs_option_number(options, "port", 1, 65535, &port, error)) {
		return -EINVAL;
	}

	if (!port) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The option port=PORT is needed");
		return -EINVAL;
	}

	return create_mount(options, ONE_SERVER, NULL, port, mnt, error);
}

static int net_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	return create_mount(options, WHOLE_NET, NULL, 0, mnt, error);
}

static void tcp_unmount(void *mnt)
{
	struct tcp_mount *mount = mnt;

	pthread_mutex_lock(&shared_lock);
	mount->unmounted = true;
	bool used = mount->thread_running;
	pthread_mutex_unlock(&shared_lock);

	/* Otherwise, the thread does it */

	if (!used) {
		free_mount(mount);
	}
}

static void release_addresses(struct addresses *addresses)
{
	pthread_mutex_lock(&shared_lock);
	bool last = !--addresses->users;
	pthread_mutex_unlock(&shared_lock);

	if (last) {
		freeaddrinfo(addresses->list);
		free(addresses);
	}
}

/* The caller is the first user of the addresses */

static int find_addresses(const struct target *target, int flags, struct addresses **addresses)
{
	const struct addrinfo hints = {
		.ai_family = AF_UNSPEC,
		.ai_socktype = SOCK_STREAM,
		.ai_protocol = IPPROTO_TCP,
		.ai_flags = flags,
	};

	struct addrinfo *list = NULL;

	*addresses = NULL;

	switch (getaddrinfo(target->host, target->port, &hints, &list)) {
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

static bool is_same_target(const struct target *a, const struct target *b)
{
	return a == b || (!strcmp(a->host, b->host) && !strcmp(a->port, b->port));
}

/* Gives the result to all the connections that wait for the same target */

static void finish_waiting_locked(struct tcp_mount *mount, const struct target *target, int error,
				  struct addresses *addresses)
{
	struct connection **link = &mount->waiting;

	while (*link) {
		struct connection *connection = *link;

		if (!is_same_target(connection->target, target)) {
			link = &connection->next_waiting;
			continue;
		}

		*link = connection->next_waiting;
		connection->waiting = false;
		connection->find_error = error;
		connection->addresses = addresses;
		if (addresses) {
			addresses->users++;
		}

		ocre_vfs_notify(connection->file);
	}
}

static void *resolve_thread(void *arg)
{
	struct tcp_mount *mount = arg;

	pthread_mutex_lock(&shared_lock);

	while (mount->waiting) {
		struct target *target = mount->waiting->target;
		struct addresses *addresses;

		/* The connection can be closed in the meantime */

		target->users++;
		pthread_mutex_unlock(&shared_lock);

		int error = find_addresses(target, 0, &addresses);

		pthread_mutex_lock(&shared_lock);
		finish_waiting_locked(mount, target, error, addresses);
		pthread_mutex_unlock(&shared_lock);

		if (addresses) {
			release_addresses(addresses);
		}

		release_target(target);
		pthread_mutex_lock(&shared_lock);
	}

	mount->thread_running = false;
	bool unmounted = mount->unmounted;

	pthread_mutex_unlock(&shared_lock);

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

	pthread_mutex_lock(&shared_lock);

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
		struct connection **link = &mount->waiting;

		while (*link) {
			link = &(*link)->next_waiting;
		}

		connection->waiting = true;
		*link = connection;
	}

	pthread_mutex_unlock(&shared_lock);

	return rc;
}

static void stop_waiting(struct connection *connection)
{
	pthread_mutex_lock(&shared_lock);

	if (connection->waiting) {
		struct connection **link = &connection->mount->waiting;

		while (*link != connection) {
			link = &(*link)->next_waiting;
		}

		*link = connection->next_waiting;
		connection->waiting = false;
	}

	pthread_mutex_unlock(&shared_lock);
}

/* All the containers share the sockets of a small system, so none of them can have all */

static int create_connection(struct tcp_mount *mount, struct ocre_vfs_file *file, struct connection **connection)
{
	if (mount->sockets >= CONFIG_OCRE_VFS_TCP_SOCKETS) {
		return -EMFILE;
	}

	*connection = calloc(1, sizeof(**connection));
	if (!*connection) {
		return -ENOMEM;
	}

	mount->sockets++;
	(*connection)->fd = -1;
	(*connection)->file = file;
	(*connection)->mount = mount;

	return 0;
}

static void close_socket(struct connection *connection)
{
	if (connection->fd >= 0) {
		ocre_vfs_unwatch(connection->file);
		close(connection->fd);
		connection->fd = -1;
	}
}

static void free_connection(struct connection *connection)
{
	close_socket(connection);
	stop_waiting(connection);

	if (connection->addresses) {
		release_addresses(connection->addresses);
	}

	if (connection->target) {
		release_target(connection->target);
	}

	connection->mount->sockets--;
	free(connection);
}

static void fail(struct connection *connection, int error)
{
	close_socket(connection);
	connection->state = FAILED;
	connection->error = error;
}

/* The functions of a driver never wait. Returns 0 or a negative errno value. */

static int prepare_socket(int fd)
{
	int flags = fcntl(fd, F_GETFL, 0);

	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK)) {
		return -errno;
	}

#ifdef FD_CLOEXEC
	fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif

	return 0;
}

/* Only for a socket that is connected: a server that listens has no other side */

static void set_connected(struct connection *connection)
{
	ocre_platform_keep_alive(connection->fd, KEEP_ALIVE_IDLE, KEEP_ALIVE_INTERVAL, KEEP_ALIVE_COUNT);
	connection->state = CONNECTED;
}

/* The same, but with a new socket that uses the interface of the mount */

static int create_socket(struct connection *connection, int family)
{
	const char *interface = connection->mount->interface;

	connection->fd = socket(family, SOCK_STREAM, IPPROTO_TCP);
	if (connection->fd < 0) {
		return -errno;
	}

	int rc = prepare_socket(connection->fd);

	return !rc && interface ? ocre_platform_bind_to_interface(connection->fd, interface) : rc;
}

/* Tries the addresses until one starts to connect */

static void connect_next(struct connection *connection)
{
	int error = connection->error ? connection->error : -EHOSTUNREACH;

	close_socket(connection);

	while (connection->next) {
		const struct addrinfo *address = connection->next;

		connection->next = address->ai_next;
		error = create_socket(connection, address->ai_family);

		if (!error) {
			if (!connect(connection->fd, address->ai_addr, address->ai_addrlen)) {
				set_connected(connection);
				return;
			}

			if (errno == EINPROGRESS) {
				connection->state = CONNECTING;
				return;
			}

			error = -errno;
		}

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
		pthread_mutex_lock(&shared_lock);
		bool waiting = connection->waiting;
		pthread_mutex_unlock(&shared_lock);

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
			set_connected(connection);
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
		case LISTENING:
			return -ENOTCONN;
		case FAILED:
			return connection->error;
		default:
			return -EAGAIN;
	}
}

/* Starts a server on all the addresses of one family. With both, a socket for IPv6 also accepts IPv4. */

static int listen_with(struct connection *connection, int family, bool both, uint16_t port)
{
	union {
		struct sockaddr any;
		struct sockaddr_in ip4;
		struct sockaddr_in6 ip6;
	} address;
	const int on = 1;
	const int only_ip6 = !both;
	int rc = create_socket(connection, family);

	if (rc) {
		return rc;
	}

	/* All zeros is every address */

	memset(&address, 0, sizeof(address));
	address.any.sa_family = family;

	if (family == AF_INET) {
		address.ip4.sin_port = htons(port);
	} else {
		address.ip6.sin6_port = htons(port);

		if (setsockopt(connection->fd, IPPROTO_IPV6, IPV6_V6ONLY, &only_ip6, sizeof(only_ip6)) && both) {
			return -EAFNOSUPPORT;
		}
	}

	/* Or a container could not start again while there are old connections. It does not allow two servers. */

	setsockopt(connection->fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

	if (bind(connection->fd, &address.any, family == AF_INET ? sizeof(address.ip4) : sizeof(address.ip6)) ||
	    listen(connection->fd, CONFIG_OCRE_VFS_TCP_QUEUE)) {
		return -errno;
	}

	return 0;
}

static int start_server(struct connection *connection, uint16_t port)
{
	static const struct {
		int family;
		bool both;
	} ways[] = {{AF_INET6, true}, {AF_INET, false}, {AF_INET6, false}};
	int rc = 0;

	for (size_t i = 0; i < sizeof(ways) / sizeof(ways[0]); i++) {
		rc = listen_with(connection, ways[i].family, ways[i].both, port);
		if (!rc) {
			connection->state = LISTENING;
			return 0;
		}

		close_socket(connection);

		/* With EADDRNOTAVAIL, the system knows IPv6, but it is disabled */

		if (rc != -EAFNOSUPPORT && rc != -EPROTONOSUPPORT && rc != -EADDRNOTAVAIL) {
			break;
		}
	}

	return rc;
}

/* address is HOST:PORT, or NULL for the target of the mount */

static int start_client(struct connection *connection, const char *address)
{
	const char *host;
	size_t len;
	uint16_t port;

	if (address) {
		if (!parse_target(address, &host, &len, &port)) {
			return -ENOENT;
		}

		connection->target = create_target(host, len, port);
		if (!connection->target) {
			return -ENOMEM;
		}
	} else {
		connection->target = connection->mount->target;
		pthread_mutex_lock(&shared_lock);
		connection->target->users++;
		pthread_mutex_unlock(&shared_lock);
	}

	/* A number does not need the thread */

	if (find_addresses(connection->target, AI_NUMERICHOST, &connection->addresses)) {
		int rc = start_resolving(connection);

		if (rc) {
			return rc;
		}
	}

	return check_connection(connection);
}

static int tcp_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct tcp_mount *mount = mnt;
	struct connection *connection = file->data;
	const char *address;

	if (connection) {
		return check_connection(connection);
	}

	const int type = find_type(mount, path, &address);
	if (type < 0) {
		return type;
	}

	if (type == DIRECTORY) {
		return -EISDIR;
	}

	int rc = create_connection(mount, file, &connection);
	if (rc) {
		return rc;
	}

	if (type == SERVER) {
		rc = start_server(connection, address ? parse_port(address) : mount->port);
	} else {
		rc = start_client(connection, address);
	}

	if (rc && rc != -EAGAIN) {
		free_connection(connection);
		return rc;
	}

	file->data = connection;

	return rc;
}

static int tcp_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	const struct connection *server = file->data;
	struct connection *connection;

	if (server->state != LISTENING) {
		return -EINVAL;
	}

	/* Before the client leaves the queue of the system, so it is not lost */

	int rc = create_connection(server->mount, client, &connection);
	if (rc) {
		return rc;
	}

	connection->fd = accept(server->fd, NULL, NULL);
	if (connection->fd < 0) {
		/* Or the client has already ended the connection */

		rc = errno == ECONNABORTED || errno == EPROTO || errno == EINTR ? -EAGAIN : -errno;
	} else {
		rc = prepare_socket(connection->fd);
	}

	if (rc) {
		free_connection(connection);
		return rc;
	}

	set_connected(connection);
	client->data = connection;

	return 0;
}

static void tcp_close(struct ocre_vfs_file *file)
{
	free_connection(file->data);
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
		case LISTENING:
			if (poll_socket(connection, POLLIN)) {
				return OCRE_VFS_READ;
			}

			ocre_vfs_watch(file, connection->fd, OCRE_VFS_READ, timeout);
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

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int tcp_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const char *address;
	int type = find_type(mnt, path, &address);

	if (type < 0) {
		return type;
	}

	st->type = type == DIRECTORY ? OCRE_VFS_DIRECTORY : OCRE_VFS_SOCKET_STREAM;

	return 0;
}

/* There is a file for every address and port, so only the directories have names that can be listed */

static int tcp_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	static const char *const names[] = {"tcp", "listen"};
	const struct tcp_mount *mount = mnt;
	const char *address;
	int type = find_type(mount, path, &address);

	if (type != DIRECTORY) {
		return type < 0 ? type : -ENOTDIR;
	}

	if (mount->layout != WHOLE_NET || *path || index >= sizeof(names) / sizeof(names[0])) {
		return -ENOENT;
	}

	return (size_t)snprintf(name, size, "%s", names[index]) < size ? 0 : -ENAMETOOLONG;
}

static const char *const client_options[] = {"dst", "port", "interface", NULL};

const struct ocre_vfs_driver ocre_vfs_tcp_client_driver = {
	.name = "tcp_client",
	.options = client_options,
	.mount = client_mount,
	.unmount = tcp_unmount,
	.open = tcp_open,
	.close = tcp_close,
	.read = tcp_read,
	.write = tcp_write,
	.poll = tcp_poll,
	.shutdown = tcp_shutdown,
	.stat = tcp_stat,
	.readdir = tcp_readdir,
};

static const char *const server_options[] = {"port", "interface", NULL};

const struct ocre_vfs_driver ocre_vfs_tcp_server_driver = {
	.name = "tcp_server",
	.options = server_options,
	.mount = server_mount,
	.unmount = tcp_unmount,
	.open = tcp_open,
	.close = tcp_close,
	.read = tcp_read,
	.write = tcp_write,
	.poll = tcp_poll,
	.accept = tcp_accept,
	.shutdown = tcp_shutdown,
	.stat = tcp_stat,
};

static const char *const net_options[] = {"interface", NULL};

const struct ocre_vfs_driver ocre_vfs_net_driver = {
	.name = "net",
	.options = net_options,
	.mount = net_mount,
	.unmount = tcp_unmount,
	.open = tcp_open,
	.close = tcp_close,
	.read = tcp_read,
	.write = tcp_write,
	.poll = tcp_poll,
	.accept = tcp_accept,
	.shutdown = tcp_shutdown,
	.stat = tcp_stat,
	.readdir = tcp_readdir,
};
