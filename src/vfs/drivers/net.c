/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE /* EAI_NODATA */
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/socket.h>

#include "../drivers.h"

LOG_MODULE_REGISTER(vfs_net, CONFIG_OCRE_LOG_LEVEL);

/*
 * The network, with three drivers:
 *
 * - tcp_client: each time that the file is opened, it is a new connection to the server of the options dst=HOST and
 *   port=PORT.
 * - tcp_server: the file is a server, and accept() gives a new file for each client.
 * - net: a directory with both of them, tcp/HOST:PORT and tcp-listen/[ADDRESS:]PORT, and with UDP, udp/HOST:PORT and
 *   udp-listen/[ADDRESS:]PORT. dns/NAME has the addresses of a name, and sockets/NUMBER what is known about an open
 *   socket.
 *
 * What is written is sent, and what is received can be read. When the other side closes a connection, a read returns
 * the end of the file. With UDP, each read and each write is one datagram.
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

/* The file of a name has at most so many addresses */

#define MAX_ADDRESSES	    16

/* A line with an address is never longer: "[IPv6%4294967295]:65535", and its end. This is also what a read of a
 * datagram needs for it, so that it does not depend on the address if the datagram fits. */

#define ADDRESS_LINE	    64

/* So long a datagram waits for a buffer. After this, it probably needs more buffers than the system has. */

#define FULL_WAIT	    INT64_C(1000000000)

union socket_address {
	struct sockaddr any;
	struct sockaddr_in ip4;
	struct sockaddr_in6 ip6;
};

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
	ONE_SERVER, /* The file is a server */
	WHOLE_NET,  /* The directory of the driver net */
};

/* What the options of the driver net allow */

enum {
	ALLOW_CONNECT = 1 << 0,
	ALLOW_LISTEN = 1 << 1,
	ALLOW_UDP = 1 << 2,
#ifdef CONFIG_OCRE_VFS_NET_UDP
	ALLOW_ALL = ALLOW_CONNECT | ALLOW_LISTEN | ALLOW_UDP,
#else
	ALLOW_ALL = ALLOW_CONNECT | ALLOW_LISTEN,
#endif
};

struct net_mount {
	enum layout layout;
	struct target *target; /* Only for ONE_CLIENT */
	unsigned int allowed;  /* Only for WHOLE_NET */
	uint16_t port;	       /* Of the server. For WHOLE_NET, it is the only one that is allowed, or 0 for all */
	char *interface;       /* NULL for all of them */

	/* A list of the files that are open and have a socket, or will have one. Each one has its own number, which is
	 * not used again. */

	struct connection *sockets;
	unsigned int sockets_count;
	uint64_t last_id;

	/* Some threads find the addresses for all the files. They cannot be interrupted, so they go on when the files
	 * are closed. With a limit, a container that opens and closes files many times cannot use up the threads of the
	 * system. With more than one, a name that nobody answers does not stop the others. */

	unsigned int threads;
	const struct target *asking[CONFIG_OCRE_VFS_NET_LOOKUPS]; /* What they are looking for now, or NULL */
	bool unmounted;
	struct connection *waiting; /* A list. The first one is the next. */
};

/* What a file is */

enum type {
	DIRECTORY,
	CLIENT,
	SERVER,
	UDP_CLIENT,
	UDP_SERVER, /* For datagrams from and to everybody. The address is in a line before each of them */
	NAME,	    /* A text with the addresses of a name */
	SOCKET,	    /* A text about another file that is open */
};

enum state {
	RESOLVING,
	CONNECTING,
	CONNECTED, /* For UDP, this is always so when there is a socket */
	LISTENING,
	FAILED,
	TEXT, /* There is something to read, and no socket */
};

/* An open file: a connection, a server, a socket for UDP, or a text */

struct connection {
	enum type type;
	enum state state;
	int error;		     /* Negative errno value, for FAILED */
	int fd;			     /* -1 if there is no socket */
	int family;		     /* Of the socket */
	bool both;		     /* The socket is for IPv6, and also for IPv4 */
	int64_t full_since;	     /* When the system had no buffer for a datagram, or 0 */
	int64_t full_last;	     /* When it was tried for the last time since then */
	union socket_address remote; /* The other side. AF_UNSPEC if there is none */
	struct addrinfo *next;	     /* The next address to try */
	struct net_mount *mount;
	struct target *target; /* NULL for a server and its clients */

	/* For the list of the mount */

	uint64_t id;
	struct connection *next_socket;

	/* Only for TEXT */

	char *text;
	const char *rest; /* What was not read yet */

	/* Protected by shared_lock while it is waiting for the thread */

	struct ocre_vfs_file *file;
	struct connection *next_waiting;
	bool waiting;
	int find_error;
	struct addresses *addresses;
};

/* If the build does not have UDP, the compiler leaves out what is only for it */

static bool is_udp(const struct connection *connection)
{
#ifdef CONFIG_OCRE_VFS_NET_UDP
	return connection->type == UDP_CLIENT || connection->type == UDP_SERVER;
#else
	return false;
#endif
}

static bool is_text(enum type type)
{
	return type == NAME || type == SOCKET;
}

/* Only digits, and not more than max. Returns false if it is not valid. */

static bool parse_number(const char *text, uint64_t max, uint64_t *number)
{
	*number = 0;

	for (const char *c = text; *c; c++) {
		const unsigned int digit = (unsigned int)(*c - '0');

		if (digit > 9 || *number > (max - digit) / 10) {
			return false;
		}

		*number = *number * 10 + digit;
	}

	return *text;
}

static bool parse_port(const char *text, uint16_t *port)
{
	uint64_t number;
	const bool valid = parse_number(text, UINT16_MAX, &number);

	*port = valid ? (uint16_t)number : 0;

	return valid;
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

/* Gets a host without the brackets. An address with ':' has to be between [ and ]. Returns false if it is not valid. */

static bool parse_host(const char *text, size_t text_len, const char **host, size_t *len)
{
	*host = text;
	*len = text_len;

	if (text_len > 1 && text[0] == '[' && text[text_len - 1] == ']') {
		(*host)++;
		*len -= 2;
	} else if (memchr(text, ':', text_len)) {
		return false;
	}

	return *len && !memchr(text, '/', text_len);
}

/* Splits HOST:PORT. The port can be 0. Returns false if it is not valid. */

static bool parse_target(const char *text, const char **host, size_t *len, uint16_t *port)
{
	const char *colon = strrchr(text, ':');

	return colon && parse_port(colon + 1, port) && parse_host(text, colon - text, host, len);
}

/* An address that is a number. The host has no brackets. Returns false if it is not valid. */

static bool parse_address(const char *host, size_t len, uint16_t port, union socket_address *address)
{
	char copy[ADDRESS_LINE];
	uint64_t scope = 0;

	if (len >= sizeof(copy)) {
		return false;
	}

	memcpy(copy, host, len);
	copy[len] = '\0';
	memset(address, 0, sizeof(*address));

	if (inet_pton(AF_INET, copy, &address->ip4.sin_addr) == 1) {
		address->ip4.sin_family = AF_INET;
		address->ip4.sin_port = htons(port);
		return true;
	}

	char *percent = strchr(copy, '%');

	if (percent) {
		*percent = '\0';
		if (!parse_number(percent + 1, UINT32_MAX, &scope)) {
			return false;
		}
	}

	memset(address, 0, sizeof(*address));
	address->ip6.sin6_family = AF_INET6;
	address->ip6.sin6_port = htons(port);
	address->ip6.sin6_scope_id = scope;

	/* Some systems have less room for the number of the interface */

	return address->ip6.sin6_scope_id == scope && inet_pton(AF_INET6, copy, &address->ip6.sin6_addr) == 1;
}

/* The address of a server: PORT, or ADDRESS:PORT with a number. Without ADDRESS, the family is AF_UNSPEC. */

static bool parse_own_address(const char *text, union socket_address *address, uint16_t *port)
{
	const char *host;
	size_t len;

	memset(address, 0, sizeof(*address));
	address->any.sa_family = AF_UNSPEC;

	return parse_port(text, port) ||
	       (parse_target(text, &host, &len, port) && parse_address(host, len, *port, address));
}

/* An address for IPv4 inside of one for IPv6 */

static const uint8_t mapped[12] = {[10] = 0xff, [11] = 0xff};

static bool is_mapped(const union socket_address *address)
{
	return address->any.sa_family == AF_INET6 && !memcmp(&address->ip6.sin6_addr, mapped, sizeof(mapped));
}

/* Writes an address in the only form that is used everywhere. So what a container reads can be a part of a path or of a
 * datagram. Returns the length. */

static size_t format_address(const union socket_address *address, bool with_port, char *text, size_t size)
{
	const uint8_t *bytes = (const uint8_t *)&address->ip6.sin6_addr;
	char number[INET6_ADDRSTRLEN] = "";
	char scope[12] = "";
	uint16_t port;
	bool brackets = false;

	switch (address->any.sa_family) {
		case AF_INET:
			inet_ntop(AF_INET, &address->ip4.sin_addr, number, sizeof(number));
			port = ntohs(address->ip4.sin_port);
			break;
		case AF_INET6:
			port = ntohs(address->ip6.sin6_port);
			if (is_mapped(address)) {
				inet_ntop(AF_INET, bytes + sizeof(mapped), number, sizeof(number));
				break;
			}

			brackets = true;
			inet_ntop(AF_INET6, bytes, number, sizeof(number));
			if (address->ip6.sin6_scope_id) {
				snprintf(scope, sizeof(scope), "%%%u", (unsigned int)address->ip6.sin6_scope_id);
			}
			break;
		default:
			*text = '\0';
			return 0;
	}

	int len = snprintf(text, size, "%s%s%s%s", brackets ? "[" : "", number, scope, brackets ? "]" : "");

	if (with_port) {
		len += snprintf(text + len, size - len, ":%u", port);
	}

	return len;
}

/* Multicast and broadcast. The systems do not agree about what they need for them, so the driver refuses them. */

static bool is_for_many(const union socket_address *address)
{
	const uint8_t *bytes = (const uint8_t *)&address->ip6.sin6_addr;

	if (address->any.sa_family == AF_INET) {
		return *(const uint8_t *)&address->ip4.sin_addr >= 224;
	}

	return bytes[0] == 0xff || (is_mapped(address) && bytes[sizeof(mapped)] >= 224);
}

static struct connection *find_socket(const struct net_mount *mount, const char *number)
{
	struct connection *found = NULL;
	uint64_t id;

	if (parse_number(number, UINT64_MAX, &id)) {
		found = mount->sockets;
		while (found && found->id != id) {
			found = found->next_socket;
		}
	}

	return found;
}

/* What is in the directory of the driver net */

static const struct {
	const char *name;
	unsigned int allowed; /* One of these is enough */
	enum type type;
} directories[] = {
	{"tcp", ALLOW_CONNECT, CLIENT},		  {"tcp-listen", ALLOW_LISTEN, SERVER},
#ifdef CONFIG_OCRE_VFS_NET_UDP
	{"udp", ALLOW_UDP, UDP_CLIENT},		  {"udp-listen", ALLOW_UDP, UDP_SERVER},
#endif
	{"dns", ALLOW_CONNECT | ALLOW_UDP, NAME}, {"sockets", ALLOW_CONNECT | ALLOW_LISTEN | ALLOW_UDP, SOCKET},
};

#define DIRECTORIES_COUNT (sizeof(directories) / sizeof(directories[0]))

/* Returns 0 or a negative errno value */

static int check_name(const struct net_mount *mount, enum type type, const char *name)
{
	union socket_address address;
	const char *host;
	size_t len;
	uint16_t port;
	bool valid;

	switch (type) {
		case CLIENT:
		case UDP_CLIENT:
			valid = parse_target(name, &host, &len, &port) && port;
			break;
		case SERVER:
			valid = parse_own_address(name, &address, &port);
			if (valid && mount->port && port != mount->port) {
				return -EACCES;
			}
			break;
		case UDP_SERVER:
			valid = parse_own_address(name, &address, &port);
			break;
		case NAME:
			valid = parse_host(name, strlen(name), &host, &len);
			break;
		default:
			valid = find_socket(mount, name) != NULL;
	}

	return valid ? 0 : -ENOENT;
}

/* If the file has its own address, name, or number, address is this text, which is valid. Otherwise, it is NULL.
 * Returns the type, or a negative errno value if there is no such file. */

static int find_type(const struct net_mount *mount, const char *path, const char **address)
{
	const size_t len = strcspn(path, "/");

	*address = NULL;

	if (mount->layout != WHOLE_NET) {
		return *path ? -ENOTDIR : mount->layout == ONE_CLIENT ? CLIENT : SERVER;
	}

	if (!*path) {
		return DIRECTORY;
	}

	for (size_t i = 0; i < DIRECTORIES_COUNT; i++) {
		if (strncmp(directories[i].name, path, len) || directories[i].name[len]) {
			continue;
		}

		if (!(directories[i].allowed & mount->allowed)) {
			return -EACCES;
		}

		if (!path[len]) {
			return DIRECTORY;
		}

		*address = path + len + 1;

		const int rc = check_name(mount, directories[i].type, *address);

		return rc ? rc : (int)directories[i].type;
	}

	return -ENOENT;
}

static void free_mount(struct net_mount *mount)
{
	if (mount->target) {
		release_target(mount->target);
	}

	free(mount->interface);
	free(mount);
}

/* The functions of a driver never wait, and a program that the host starts must not get a socket of a container: it
 * would keep the connection, or the port, after the container has closed it. Another thread can start one at any time,
 * so the socket has both flags from the beginning. Return the socket or a negative errno value. */

#ifdef SOCK_CLOEXEC
static int open_socket(int family, int type, int protocol)
{
	const int fd = socket(family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, protocol);

	return fd < 0 ? -errno : fd;
}

static int accept_client(int server, struct sockaddr *address, socklen_t *len)
{
	const int fd = accept4(server, address, len, SOCK_NONBLOCK | SOCK_CLOEXEC);

	return fd < 0 ? -errno : fd;
}
#else
/* A system without these flags cannot start other programs */

static int set_nonblock(int fd)
{
	if (fd < 0) {
		return -errno;
	}

	const int flags = fcntl(fd, F_GETFL, 0);

	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK)) {
		const int error = errno;

		close(fd);
		return -error;
	}

	return fd;
}

static int open_socket(int family, int type, int protocol)
{
	return set_nonblock(socket(family, type, protocol));
}

static int accept_client(int server, struct sockaddr *address, socklen_t *len)
{
	return set_nonblock(accept(server, address, len));
}
#endif

/* The container is not created if the system cannot do it. But an interface can also appear later, for example if it is
 * for Wi-Fi or a VPN. */

static int check_interface(const char *name, struct ocre_error *error)
{
	int fd = open_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (fd < 0) {
		fd = open_socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
	}

	if (fd < 0) {
		LOG_ERR("Failed to create a socket to check the interface '%s': errno=%d", name, -fd);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a socket to check the interface '%s': %s",
			       name, strerror(-fd));
		return fd;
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
	struct net_mount *mount = calloc(1, sizeof(*mount));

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
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"The options dst=HOST and port=PORT are needed. If the container has to choose the server, "
			"use the driver 'net' with the option 'connect'");
		return -EINVAL;
	}

	if (ocre_vfs_option_number(options, "port", 1, 65535, &port, error)) {
		return -EINVAL;
	}

	if (!host || !*host || !port) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The options dst=HOST and port=PORT need each other");
		return -EINVAL;
	}

	size_t len = strlen(host);

	/* An address for IPv6 can have the brackets that the driver net needs, and that its files of dns have */

	if (host[0] == '[') {
		if (len < 3 || host[len - 1] != ']') {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The address in dst='%s' is not complete", host);
			return -EINVAL;
		}

		host++;
		len -= 2;
	}

	struct target *target = create_target(host, len, port);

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
	static const struct {
		const char *name;
		unsigned int allowed;
	} limits[] = {{"connect", ALLOW_CONNECT}, {"listen", ALLOW_LISTEN}, {"udp", ALLOW_UDP}};
	unsigned int allowed = 0;
	uint64_t port = 0;

	for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
		const char *value = ocre_vfs_option(options, limits[i].name);

		if (!value) {
			continue;
		}

		allowed |= limits[i].allowed;

		/* Whoever gives a value to the others wants a limit that does not exist */

		if (*value && limits[i].allowed != ALLOW_LISTEN) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The option '%s' cannot have a value", limits[i].name);
			return -EINVAL;
		}

		if (*value && ocre_vfs_option_number(options, limits[i].name, 1, UINT16_MAX, &port, error)) {
			return -EINVAL;
		}
	}

#ifndef CONFIG_OCRE_VFS_NET_UDP
	if (allowed & ALLOW_UDP) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The option 'udp' does not work, because this build does not have "
			       "CONFIG_OCRE_VFS_NET_UDP");
		return -ENOTSUP;
	}
#endif

	const int rc = create_mount(options, WHOLE_NET, NULL, (uint16_t)port, mnt, error);

	if (!rc) {
		struct net_mount *mount = *mnt;

		mount->allowed = allowed ? allowed : ALLOW_ALL;
	}

	return rc;
}

static void net_unmount(void *mnt)
{
	struct net_mount *mount = mnt;

	pthread_mutex_lock(&shared_lock);
	mount->unmounted = true;
	const bool used = mount->threads;
	pthread_mutex_unlock(&shared_lock);

	/* Otherwise, the last thread does it */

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
		/* Some systems do not accept an empty list here */

		if (addresses->list) {
			freeaddrinfo(addresses->list);
		}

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

	/* The file of a name has no port */

	const char *port = strcmp(target->port, "0") ? target->port : NULL;
	struct addrinfo *list = NULL;

	*addresses = NULL;

	switch (getaddrinfo(target->host, port, &hints, &list)) {
		case 0:
			break;
		case EAI_MEMORY:
			return -ENOMEM;
		case EAI_NONAME:
#ifdef EAI_NODATA
		case EAI_NODATA:
#endif
			return -ENOENT;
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

static void finish_waiting_locked(struct net_mount *mount, const struct target *target, int error,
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

static bool is_asked_locked(const struct net_mount *mount, const struct target *target)
{
	for (size_t i = 0; i < CONFIG_OCRE_VFS_NET_LOOKUPS; i++) {
		if (mount->asking[i] && is_same_target(mount->asking[i], target)) {
			return true;
		}
	}

	return false;
}

/* The next one that no thread is looking for, or NULL */

static struct target *next_target_locked(const struct net_mount *mount)
{
	const struct connection *connection = mount->waiting;

	while (connection && is_asked_locked(mount, connection->target)) {
		connection = connection->next_waiting;
	}

	return connection ? connection->target : NULL;
}

static void *resolve_thread(void *arg)
{
	struct net_mount *mount = arg;
	struct target *target;

	pthread_mutex_lock(&shared_lock);

	while ((target = next_target_locked(mount))) {
		const struct target **place = mount->asking;
		struct addresses *addresses;

		/* There are not more threads than places */

		while (*place) {
			place++;
		}

		/* The connection can be closed in the meantime */

		target->users++;
		*place = target;
		pthread_mutex_unlock(&shared_lock);

		int error = find_addresses(target, 0, &addresses);

		pthread_mutex_lock(&shared_lock);
		*place = NULL;
		finish_waiting_locked(mount, target, error, addresses);
		pthread_mutex_unlock(&shared_lock);

		if (addresses) {
			release_addresses(addresses);
		}

		release_target(target);
		pthread_mutex_lock(&shared_lock);
	}

	const bool last = !--mount->threads && mount->unmounted;

	pthread_mutex_unlock(&shared_lock);

	if (last) {
		free_mount(mount);
	}

	return NULL;
}

/* Waits for a thread of the mount, and starts one if this helps */

static int start_resolving(struct connection *connection)
{
	struct net_mount *mount = connection->mount;
	struct connection **link = &mount->waiting;
	pthread_t thread;
	int rc = 0;

	pthread_mutex_lock(&shared_lock);

	/* All who wait for the same target get the same answer */

	bool asked = is_asked_locked(mount, connection->target);

	while (*link) {
		asked = asked || is_same_target((*link)->target, connection->target);
		link = &(*link)->next_waiting;
	}

	/* On Zephyr, the attributes would have to exist for as long as the thread, because they have its stack */

	if (!asked && mount->threads < CONFIG_OCRE_VFS_NET_LOOKUPS) {
		if (!pthread_create(&thread, NULL, resolve_thread, mount)) {
			pthread_detach(thread);
			mount->threads++;
		} else if (!mount->threads) {
			/* Its error is usually EAGAIN, which would mean to wait */

			rc = -EMFILE;
		}
	}

	if (!rc) {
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

static int create_connection(struct net_mount *mount, struct ocre_vfs_file *file, enum type type,
			     struct connection **connection)
{
	/* A text has no socket. If it counted, a container could not ask about its sockets when it has all of them. */

	if (!is_text(type) && mount->sockets_count >= CONFIG_OCRE_VFS_NET_SOCKETS) {
		return -EMFILE;
	}

	*connection = calloc(1, sizeof(**connection));
	if (!*connection) {
		return -ENOMEM;
	}

	(*connection)->type = type;
	(*connection)->fd = -1;
	(*connection)->remote.any.sa_family = AF_UNSPEC;
	(*connection)->file = file;
	(*connection)->mount = mount;

	if (!is_text(type)) {
		struct connection **link = &mount->sockets;

		while (*link) {
			link = &(*link)->next_socket;
		}

		*link = *connection;
		(*connection)->id = ++mount->last_id;
		mount->sockets_count++;
	}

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

	if (!is_text(connection->type)) {
		struct connection **link = &connection->mount->sockets;

		while (*link != connection) {
			link = &(*link)->next_socket;
		}

		*link = connection->next_socket;
		connection->mount->sockets_count--;
	}

	free(connection->text);
	free(connection);
}

/* The same, right after create_connection(). The container never got the number, so the next file gets it. */

static void discard_connection(struct connection *connection)
{
	if (!is_text(connection->type)) {
		connection->mount->last_id--;
	}

	free_connection(connection);
}

static void fail(struct connection *connection, int error)
{
	close_socket(connection);
	connection->state = FAILED;
	connection->error = error;
}

/* Only for a socket that is connected: a server that listens has no other side */

static void set_connected(struct connection *connection)
{
	const int on = 1;

	connection->state = CONNECTED;

	if (!is_udp(connection)) {
		ocre_platform_keep_alive(connection->fd, KEEP_ALIVE_IDLE, KEEP_ALIVE_INTERVAL, KEEP_ALIVE_COUNT);

		/* Without this, the second of two small writes can wait 40 ms for the other side. A container has no
		 * way to ask for it. If a system does not know it, it is only slower. */

		setsockopt(connection->fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
	}
}

/* The same, but with a new socket that uses the interface of the mount */

static int create_socket(struct connection *connection, int family)
{
	const char *interface = connection->mount->interface;
	const int fd = is_udp(connection) ? open_socket(family, SOCK_DGRAM, IPPROTO_UDP)
					  : open_socket(family, SOCK_STREAM, IPPROTO_TCP);

	if (fd < 0) {
		return fd;
	}

	connection->fd = fd;
	connection->family = family;

	return interface ? ocre_platform_bind_to_interface(fd, interface) : 0;
}

/* The error of a connection with several addresses is the one of the last address, but one that could not even be tried
 * does not hide what the others have said. For example, a computer without IPv6 has ENETUNREACH for these addresses. */

static int choose_error(int before, int error)
{
	/* Linux has this for UDP if no port is free. For the caller of a driver, it would mean to wait. */

	if (error == -EAGAIN) {
		error = -EADDRNOTAVAIL;
	}

	return before && (error == -ENETUNREACH || error == -EADDRNOTAVAIL || error == -EAFNOSUPPORT) ? before : error;
}

/* Tries the addresses until one starts to connect */

static void connect_next(struct connection *connection)
{
	int error = connection->error;

	close_socket(connection);

	while (connection->next) {
		const struct addrinfo *address = connection->next;

		connection->next = address->ai_next;
		memcpy(&connection->remote, address->ai_addr,
		       address->ai_addrlen < sizeof(connection->remote) ? address->ai_addrlen
									: sizeof(connection->remote));

		if (is_udp(connection) && is_for_many(&connection->remote)) {
			error = -EACCES;
			continue;
		}

		int rc = create_socket(connection, address->ai_family);

		if (!rc) {
			if (!connect(connection->fd, address->ai_addr, address->ai_addrlen)) {
				set_connected(connection);
				return;
			}

			if (errno == EINPROGRESS) {
				connection->state = CONNECTING;
				connection->error = error;
				return;
			}

			rc = -errno;
		}

		error = choose_error(error, rc);
		close_socket(connection);
	}

	fail(connection, error ? error : -EHOSTUNREACH);
}

static int poll_socket(const struct connection *connection, short events)
{
	struct pollfd pfd = {.fd = connection->fd, .events = events};

	return poll(&pfd, 1, 0) > 0 ? pfd.revents : 0;
}

static void set_text(struct connection *connection, char *text)
{
	connection->text = text;
	connection->rest = text;
	connection->state = TEXT;
}

/* The addresses of a name: one in each line, in the form that a path needs */

static void write_names(struct connection *connection)
{
	const struct addrinfo *first = connection->addresses->list;
	size_t count = 0;

	for (const struct addrinfo *address = first; address && count < MAX_ADDRESSES; address = address->ai_next) {
		count++;
	}

	if (!count) {
		fail(connection, -ENOENT);
		return;
	}

	char *text = malloc(count * ADDRESS_LINE);
	size_t len = 0;

	if (!text) {
		fail(connection, -ENOMEM);
		return;
	}

	for (const struct addrinfo *address = first; count > 0; address = address->ai_next, count--) {
		len += format_address((const union socket_address *)address->ai_addr, false, text + len,
				      ADDRESS_LINE - 1);
		text[len++] = '\n';
	}

	text[len] = '\0';
	set_text(connection, text);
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
			/* A connection only needs to know that there is no way to the server */

			const bool unknown = connection->type != NAME && connection->find_error == -ENOENT;

			fail(connection, unknown ? -EHOSTUNREACH : connection->find_error);
			return;
		}

		if (connection->type == NAME) {
			write_names(connection);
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
			connection->error = choose_error(connection->error, -error);
			connect_next(connection);

			/* Another thread can wait for the socket that is closed now */

			ocre_vfs_notify(connection->file);
		}
	}
}

static const char *state_name(const struct connection *connection)
{
	switch (connection->state) {
		case CONNECTED:
			return is_udp(connection) ? "open" : "connected";
		case LISTENING:
			return "listening";
		case FAILED:
			return "failed";
		default:
			return "connecting";
	}
}

/* What the file of a socket has. It does not change after it was opened. */

static int describe_socket(struct connection *connection, const char *number)
{
	struct connection *other = find_socket(connection->mount, number);
	union socket_address address = {.any.sa_family = AF_UNSPEC};
	socklen_t len = sizeof(address);
	char local[ADDRESS_LINE], remote[ADDRESS_LINE];
	const size_t size = 3 * ADDRESS_LINE;

	/* The path was checked before, with the same lock */

	advance(other);

	if (other->fd >= 0 && getsockname(other->fd, &address.any, &len)) {
		address.any.sa_family = AF_UNSPEC;
	}

	format_address(&address, true, local, sizeof(local));
	format_address(&other->remote, true, remote, sizeof(remote));

	char *text = malloc(size);

	if (!text) {
		return -ENOMEM;
	}

	snprintf(text, size, "state %s\nlocal %s\nremote %s\n", state_name(other), local, remote);
	set_text(connection, text);

	return 0;
}

/* 0 if it is connected, or what the functions of the driver have to return */

static int check_connection(struct connection *connection)
{
	advance(connection);

	switch (connection->state) {
		case CONNECTED:
		case TEXT:
			return 0;
		case LISTENING:
			return -ENOTCONN;
		case FAILED:
			return connection->error;
		default:
			return -EAGAIN;
	}
}

/* Starts a server on this address. With both, it is the one for all of IPv6, and also accepts IPv4. */

static int listen_with(struct connection *connection, const union socket_address *address, bool both)
{
	const int family = address->any.sa_family;
	const socklen_t len = family == AF_INET ? sizeof(address->ip4) : sizeof(address->ip6);
	const int on = 1;
	const int only_ip6 = !both;
	int rc = create_socket(connection, family);

	if (rc) {
		return rc;
	}

	if (family == AF_INET6 && setsockopt(connection->fd, IPPROTO_IPV6, IPV6_V6ONLY, &only_ip6, sizeof(only_ip6)) &&
	    both) {
		return -EAFNOSUPPORT;
	}

	connection->both = both;

	/* Or a container could not start again while there are old connections. It does not allow two servers, but with
	 * UDP it would. */

	if (!is_udp(connection)) {
		setsockopt(connection->fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	}

	if (bind(connection->fd, &address->any, len) ||
	    (!is_udp(connection) && listen(connection->fd, CONFIG_OCRE_VFS_TCP_QUEUE))) {
		return -errno;
	}

	connection->state = is_udp(connection) ? CONNECTED : LISTENING;

	return 0;
}

static int listen_everywhere(struct connection *connection, uint16_t port)
{
	static const struct {
		int family;
		bool both;
	} ways[] = {{AF_INET6, true}, {AF_INET, false}, {AF_INET6, false}};
	int rc = 0;

	for (size_t i = 0; i < sizeof(ways) / sizeof(ways[0]); i++) {
		union socket_address address;

		/* All zeros is every address */

		memset(&address, 0, sizeof(address));
		address.any.sa_family = ways[i].family;

		if (ways[i].family == AF_INET) {
			address.ip4.sin_port = htons(port);
		} else {
			address.ip6.sin6_port = htons(port);
		}

		rc = listen_with(connection, &address, ways[i].both);
		if (!rc) {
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

/* own is PORT or ADDRESS:PORT, or NULL for the port of the mount */

static int start_server(struct connection *connection, const char *own)
{
	union socket_address address;
	uint16_t port;

	if (!own) {
		return listen_everywhere(connection, connection->mount->port);
	}

	if (!parse_own_address(own, &address, &port)) {
		return -ENOENT;
	}

	if (address.any.sa_family == AF_UNSPEC) {
		return listen_everywhere(connection, port);
	}

	return is_udp(connection) && is_for_many(&address) ? -EACCES : listen_with(connection, &address, false);
}

/* address is HOST:PORT, the name for NAME, or NULL for the target of the mount */

static int start_client(struct connection *connection, const char *address)
{
	const char *host;
	size_t len;
	uint16_t port = 0;

	if (address) {
		const bool valid = connection->type == NAME ? parse_host(address, strlen(address), &host, &len)
							    : parse_target(address, &host, &len, &port);

		if (!valid) {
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

static int net_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct net_mount *mount = mnt;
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

	if (is_text(type) && (file->flags & OCRE_VFS_WRITE)) {
		return -EACCES;
	}

	int rc = create_connection(mount, file, type, &connection);
	if (rc) {
		return rc;
	}

	switch (type) {
		case SERVER:
		case UDP_SERVER:
			rc = start_server(connection, address);
			break;
		case SOCKET:
			rc = describe_socket(connection, address);
			break;
		default:
			rc = start_client(connection, address);
			break;
	}

	if (rc && rc != -EAGAIN) {
		discard_connection(connection);
		return rc;
	}

	file->data = connection;

	return rc;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int net_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	const struct connection *server = file->data;
	struct connection *connection;
	socklen_t len = sizeof(connection->remote);

	if (is_text(server->type)) {
		return -ENOTSOCK;
	}

	if (server->state != LISTENING) {
		return -EINVAL;
	}

	/* Before the client leaves the queue of the system, so it is not lost */

	int rc = create_connection(server->mount, client, CLIENT, &connection);
	if (rc) {
		return rc;
	}

	const int fd = accept_client(server->fd, &connection->remote.any, &len);
	if (fd < 0) {
		discard_connection(connection);

		/* Or the client has already ended the connection */

		return fd == -ECONNABORTED || fd == -EPROTO || fd == -EINTR ? -EAGAIN : fd;
	}

	connection->fd = fd;
	set_connected(connection);
	client->data = connection;

	return 0;
}

static void net_close(struct ocre_vfs_file *file)
{
	free_connection(file->data);
}

/* A line with the address of the other side, and then the datagram */

static ssize_t read_datagram(const struct connection *connection, char *buffer, size_t size)
{
	union socket_address address = {.any.sa_family = AF_UNSPEC};
	socklen_t address_len = sizeof(address);
	char line[ADDRESS_LINE];

	/* With no room for the data, some systems do not take the datagram out of the queue */

	if (size <= ADDRESS_LINE) {
		return -EINVAL;
	}

	const ssize_t received = recvfrom(connection->fd, buffer + ADDRESS_LINE, size - ADDRESS_LINE, MSG_DONTWAIT,
					  &address.any, &address_len);

	if (received < 0) {
		return -errno;
	}

	size_t len = format_address(&address, true, line, sizeof(line) - 1);

	line[len++] = '\n';
	memcpy(buffer, line, len);
	memmove(buffer + len, buffer + ADDRESS_LINE, received);

	return (ssize_t)len + received;
}

/* The result of a write to a socket for UDP. When a system has no buffer, it can say ENOBUFS at once instead of EAGAIN,
 * which means that it is worth to try again. */

static ssize_t check_sent(struct connection *connection, ssize_t sent)
{
	if (sent >= 0 || errno != ENOBUFS) {
		const ssize_t rc = sent < 0 ? -errno : sent;

		connection->full_since = 0;
		return rc;
	}

	const int64_t now = ocre_vfs_now();

	/* After a pause, it is about another datagram */

	if (!connection->full_since || now - connection->full_last > FULL_WAIT) {
		connection->full_since = now;
	}

	connection->full_last = now;

	if (now - connection->full_since < FULL_WAIT) {
		return -EAGAIN;
	}

	connection->full_since = 0;

	return -ENOBUFS;
}

static ssize_t write_datagram(struct connection *connection, const char *buffer, size_t size)
{
	union socket_address address;
	char line[ADDRESS_LINE + 1];
	const char *host;
	size_t host_len;
	uint16_t port;
	const ssize_t len = ocre_vfs_first_line(buffer, size, line, sizeof(line));

	/* Only numbers, because a write must not wait for a name. The line needs its end, and cannot have a '\0'. */

	if (len <= 0 || buffer[len - 1] != '\n' || (size_t)len != strlen(line) + 1 ||
	    !parse_target(line, &host, &host_len, &port) || !port || !parse_address(host, host_len, port, &address)) {
		return -EINVAL;
	}

	if (is_for_many(&address)) {
		return -EACCES;
	}

	if (connection->both && address.any.sa_family == AF_INET) {
		const struct in_addr ip4 = address.ip4.sin_addr;

		memset(&address, 0, sizeof(address));
		address.ip6.sin6_family = AF_INET6;
		address.ip6.sin6_port = htons(port);
		memcpy(&address.ip6.sin6_addr, mapped, sizeof(mapped));
		memcpy((uint8_t *)&address.ip6.sin6_addr + sizeof(mapped), &ip4, sizeof(ip4));
	}

	if (address.any.sa_family != connection->family) {
		return -EAFNOSUPPORT;
	}

	const ssize_t sent = check_sent(
		connection, sendto(connection->fd, buffer + len, size - len, MSG_DONTWAIT | MSG_NOSIGNAL, &address.any,
				   address.any.sa_family == AF_INET ? sizeof(address.ip4) : sizeof(address.ip6)));

	return sent < 0 ? sent : len + sent;
}

static ssize_t read_text(struct connection *connection, char *buffer, size_t size)
{
	const size_t left = strlen(connection->rest);
	const size_t len = left < size ? left : size;

	memcpy(buffer, connection->rest, len);
	connection->rest += len;

	return (ssize_t)len;
}

static ssize_t net_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct connection *connection = file->data;
	int rc = check_connection(connection);

	if (rc) {
		return rc;
	}

	if (connection->state == TEXT) {
		return read_text(connection, buffer, size);
	}

	if (is_udp(connection) && connection->type == UDP_SERVER) {
		return read_datagram(connection, buffer, size);
	}

	ssize_t received = recv(connection->fd, buffer, size, MSG_DONTWAIT);

	return received < 0 ? -errno : received;
}

static ssize_t net_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	struct connection *connection = file->data;
	int rc = check_connection(connection);

	if (rc) {
		return rc;
	}

	if (is_udp(connection) && connection->type == UDP_SERVER) {
		return write_datagram(connection, buffer, size);
	}

	ssize_t sent = send(connection->fd, buffer, size, MSG_DONTWAIT | MSG_NOSIGNAL);

	if (is_udp(connection)) {
		return check_sent(connection, sent);
	}

	return sent < 0 ? -errno : sent;
}

static int net_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct connection *connection = file->data;
	int result = 0;

	advance(connection);

	switch (connection->state) {
		case RESOLVING:
			return 0;
		case FAILED:
			return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
		case TEXT:
			return OCRE_VFS_READ;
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
		if (!is_udp(connection)) {
			return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
		}

		/* This is only about one datagram that did not arrive. The next read tells it, and then the socket
		 * works as before. */

		result |= OCRE_VFS_READ;
	}

	int missing = (OCRE_VFS_READ | OCRE_VFS_WRITE) & ~result;
	if (missing) {
		ocre_vfs_watch(file, connection->fd, missing, timeout);
	}

	return result;
}

static int net_shutdown(struct ocre_vfs_file *file, int how)
{
	struct connection *connection = file->data;

	if (is_text(connection->type)) {
		return -ENOTSOCK;
	}

	/* After open() with O_NONBLOCK, it can be connected although nobody has looked yet */

	advance(connection);

	if (connection->state != CONNECTED || is_udp(connection)) {
		return -ENOTCONN;
	}

	if (!how) {
		return -EINVAL;
	}

	int rc = shutdown(connection->fd, how == OCRE_VFS_READ ? SHUT_RD : how == OCRE_VFS_WRITE ? SHUT_WR : SHUT_RDWR);

	return rc ? -errno : 0;
}

static enum ocre_vfs_type to_file_type(enum type type)
{
	switch (type) {
		case DIRECTORY:
			return OCRE_VFS_DIRECTORY;
		case CLIENT:
		case SERVER:
			return OCRE_VFS_SOCKET_STREAM;
		case UDP_CLIENT:
		case UDP_SERVER:
			return OCRE_VFS_SOCKET_DGRAM;
		default:
			return OCRE_VFS_CHARACTER_DEVICE;
	}
}

/* Only for the driver net: the number of a socket is its name in the directory sockets */

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int net_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st)
{
	const struct connection *connection = file->data;

	st->type = to_file_type(connection->type);
	st->id = connection->id;

	return 0;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int net_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const char *address;
	int type = find_type(mnt, path, &address);

	if (type < 0) {
		return type;
	}

	st->type = to_file_type(type);

	return 0;
}

/* There is a file for every address and name, so only two directories have names that can be listed */

static int net_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	const struct net_mount *mount = mnt;
	const struct connection *item = NULL;
	const char *address;
	int len = -1;
	int type = find_type(mount, path, &address);

	if (type != DIRECTORY) {
		return type < 0 ? type : -ENOTDIR;
	}

	if (!strcmp(path, "sockets")) {
		item = mount->sockets;
	}

	for (; item && len < 0; item = item->next_socket) {
		if (!index--) {
			len = snprintf(name, size, "%llu", (unsigned long long)item->id);
		}
	}

	for (size_t i = 0; !*path && i < DIRECTORIES_COUNT && len < 0; i++) {
		if ((directories[i].allowed & mount->allowed) && !index--) {
			len = snprintf(name, size, "%s", directories[i].name);
		}
	}

	if (len < 0) {
		return -ENOENT;
	}

	return (size_t)len < size ? 0 : -ENAMETOOLONG;
}

/* One direction of a connection can end before the other one, but not on every system */

#ifdef CONFIG_OCRE_VFS_NET_NO_HALF_CLOSE
#define HALF_CLOSE ""
#else
#define HALF_CLOSE ",half-close"
#endif

static const char *const client_protocols[] = {"connection", NULL};

static const char *client_protocol(void *mnt)
{
	return "connection" HALF_CLOSE;
}

static const char *const server_protocols[] = {"server", NULL};

static const char *server_protocol(void *mnt)
{
	return "server" HALF_CLOSE;
}

static const char *const net_protocols[] = {"network", NULL};

static const char *net_protocol(void *mnt)
{
	static const char *const names[] = {
		[ALLOW_CONNECT] = "network,connect",
		[ALLOW_LISTEN] = "network,listen",
		[ALLOW_CONNECT | ALLOW_LISTEN] = "network,connect,listen",
#ifdef CONFIG_OCRE_VFS_NET_UDP
		[ALLOW_UDP] = "network,udp",
		[ALLOW_CONNECT | ALLOW_UDP] = "network,connect,udp",
		[ALLOW_LISTEN | ALLOW_UDP] = "network,listen,udp",
		[ALLOW_CONNECT | ALLOW_LISTEN | ALLOW_UDP] = "network,connect,listen,udp",
#endif
	};
	const struct net_mount *mount = mnt;

	return names[mount->allowed];
}

static const char *const client_options[] = {"dst", "port", "interface", NULL};

const struct ocre_vfs_driver ocre_vfs_tcp_client_driver = {
	.name = "tcp_client",
	.options = client_options,
	.mount = client_mount,
	.unmount = net_unmount,
	.protocols = client_protocols,
	.protocol = client_protocol,
	.open = net_open,
	.close = net_close,
	.read = net_read,
	.write = net_write,
	.poll = net_poll,
	.shutdown = net_shutdown,
	.stat = net_stat,
};

static const char *const server_options[] = {"port", "interface", NULL};

const struct ocre_vfs_driver ocre_vfs_tcp_server_driver = {
	.name = "tcp_server",
	.options = server_options,
	.mount = server_mount,
	.unmount = net_unmount,
	.protocols = server_protocols,
	.protocol = server_protocol,
	.open = net_open,
	.close = net_close,
	.read = net_read,
	.write = net_write,
	.poll = net_poll,
	.accept = net_accept,
	.shutdown = net_shutdown,
	.stat = net_stat,
};

static const char *const net_options[] = {"connect", "listen", "udp", "interface", NULL};

const struct ocre_vfs_driver ocre_vfs_net_driver = {
	.name = "net",
	.options = net_options,
	.mount = net_mount,
	.unmount = net_unmount,
	.protocols = net_protocols,
	.protocol = net_protocol,
	.open = net_open,
	.close = net_close,
	.read = net_read,
	.write = net_write,
	.poll = net_poll,
	.accept = net_accept,
	.shutdown = net_shutdown,
	.stat = net_stat,
	.file_stat = net_file_stat,
	.readdir = net_readdir,
};
