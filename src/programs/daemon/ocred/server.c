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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ipc/transport.h>

#include "server.h"

/* Clients that we have to respond to without waiting for a container */
#define MAX_ACTIVE_CLIENTS 128
#define LISTEN_BACKLOG	   16
#define RECEIVE_CHUNK_SIZE 4096
#define CLIENT_TIMEOUT_MS  10000
#define ACCEPT_RETRY_MS	   100
#define DRAIN_TIMEOUT_MS   1000
#define LOCK_RETRY_MS	   10
#define LOCK_TIMEOUT_MS	   5000

int64_t ocred_server_now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* If the standard streams are closed, the next files that we open would take their place, and get our messages and the
 * output of the containers.
 */
int ocred_server_reserve_stdio(void)
{
	int fd;

	do {
		fd = open("/dev/null", O_RDWR);
		if (fd < 0) {
			return -1;
		}
	} while (fd <= STDERR_FILENO);

	return close(fd);
}

/* Lock the directory of the control socket, so only one daemon at a time decides if a socket there is stale. Returns a
 * file descriptor to be closed to release the lock.
 */
static int lock_socket_directory(const char *path)
{
	char directory[sizeof(((struct sockaddr_un *)NULL)->sun_path)];

	/* The length was already checked */

	strcpy(directory, path);

	char *slash = strrchr(directory, '/');
	if (!slash) {
		strcpy(directory, ".");
	} else {
		slash[slash == directory ? 1 : 0] = '\0';
	}

	int fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "Failed to open directory '%s': %s\n", directory, strerror(errno));
		return -1;
	}

	/* This is normally very short. But anybody can lock a public directory, so do not wait forever. */

	int64_t deadline = ocred_server_now() + LOCK_TIMEOUT_MS;

	while (flock(fd, LOCK_EX | LOCK_NB)) {
		if ((errno != EWOULDBLOCK && errno != EINTR) || ocred_server_now() >= deadline) {
			fprintf(stderr, "Failed to lock directory '%s': %s\n", directory, strerror(errno));
			close(fd);
			return -1;
		}

		usleep(LOCK_RETRY_MS * 1000);
	}

	return fd;
}

static int listen_locked(struct server *server, const char *path, const struct sockaddr_un *address, gid_t group)
{
	struct stat st;

	/* Clean-up after a daemon that crashed. But never steal the socket of a daemon that is running, or delete
	 * anything else.
	 */

	if (!lstat(path, &st)) {
		if (!S_ISSOCK(st.st_mode)) {
			fprintf(stderr, "'%s' already exists, and it is not a socket\n", path);
			return -1;
		}

		int s = ocre_ipc_connect(path);
		if (s >= 0) {
			fprintf(stderr, "There is already a daemon listening on '%s'\n", path);
			close(s);
			return -1;
		}

		if (errno != ECONNREFUSED) {
			fprintf(stderr, "Cannot use control socket '%s': %s\n", path, strerror(errno));
			return -1;
		}

		if (unlink(path)) {
			fprintf(stderr, "Failed to remove stale socket '%s': %s\n", path, strerror(errno));
			return -1;
		}
	}

	server->listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (server->listener < 0) {
		perror("socket");
		return -1;
	}

	/* Whoever can connect to the socket can run containers and mount directories with the permissions of the
	 * daemon. So only allow the same user, unless there is a group for this.
	 */

	const bool has_group = group != (gid_t)-1;
	mode_t old_umask = umask(has_group ? 0117 : 0177);
	int rc = bind(server->listener, (const struct sockaddr *)address, sizeof(*address));
	int bind_errno = errno;
	umask(old_umask);

	if (rc) {
		fprintf(stderr, "Failed to bind socket '%s': %s\n", path, strerror(bind_errno));
		goto error;
	}

	/* Nobody can connect until we listen */

	if (has_group && lchown(path, -1, group)) {
		fprintf(stderr, "Failed to set the group of socket '%s': %s\n", path, strerror(errno));
		unlink(path);
		goto error;
	}

	if (listen(server->listener, LISTEN_BACKLOG)) {
		perror("listen");
		unlink(path);
		goto error;
	}

	return 0;

error:
	close(server->listener);
	server->listener = -1;

	return -1;
}

int ocred_server_listen(struct server *server, const char *path, gid_t group)
{
	struct sockaddr_un address;

	if (ocre_ipc_address(path, &address)) {
		fprintf(stderr, "Invalid control socket path '%s'. It must have at most %zu characters\n", path,
			sizeof(address.sun_path) - 1);
		return -1;
	}

	int lock = lock_socket_directory(path);
	if (lock < 0) {
		return -1;
	}

	int rc = listen_locked(server, path, &address, group);

	close(lock);

	return rc;
}

static void client_close(struct client *client)
{
	client->state = CLIENT_CLOSED;
}

static void client_close_fds(struct client *client)
{
	for (size_t i = 0; i < client->fd_count; i++) {
		close(client->fds[i]);
	}

	client->fd_count = 0;
}

static void client_free(struct client *client)
{
	client_close_fds(client);
	close(client->socket);
	free(client->rx);
	free(client->tx);
	free(client);
}

static void free_closed_clients(struct server *server)
{
	struct client **next = &server->clients;

	while (*next) {
		struct client *client = *next;

		if (client->state == CLIENT_CLOSED) {
			*next = client->next;
			client_free(client);
		} else {
			next = &client->next;
		}
	}
}

static void client_send(struct client *client)
{
	while (client->tx_sent < client->tx_len) {
		ssize_t n = send(client->socket, client->tx + client->tx_sent, client->tx_len - client->tx_sent,
				 MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			if (errno != EAGAIN) {
				/* Client is gone */
				client_close(client);
			}
			return;
		}

		client->tx_sent += n;
	}

	client_close(client);
}

void ocred_server_respond(struct client *client, const struct ocre_ipc_response *response)
{
	if (response->error) {
		fprintf(stderr, "Response: %s: %s (result=%d)\n", ocre_ipc_strcommand(response->command),
			ocre_ipc_strerror(response->error), response->result);
	}

	enum ocre_ipc_error error = ocre_ipc_response_encode(response, &client->tx, &client->tx_len);
	if (error) {
		const struct ocre_ipc_response failure = {.command = response->command, .error = error};

		fprintf(stderr, "Failed to encode the response: %s\n", ocre_ipc_strerror(error));

		if (ocre_ipc_response_encode(&failure, &client->tx, &client->tx_len)) {
			client_close(client);
			return;
		}
	}

	client->state = CLIENT_SENDING;
	client->deadline = ocred_server_now() + CLIENT_TIMEOUT_MS;

	client_send(client);
}

void ocred_server_respond_result(struct client *client, uint32_t command, uint32_t error, int32_t result)
{
	const struct ocre_ipc_response response = {.command = command, .error = error, .result = result};

	ocred_server_respond(client, &response);
}

/* Each client that waits uses a file descriptor for as long as the container runs. Leave some for the containers, and
 * for the clients that can kill them.
 */
static bool too_many_waiting(const struct server *server)
{
	rlim_t count = 0;
	struct rlimit limit;
	const struct client *client;

	LL_FOREACH(server->clients, client)
	{
		if (client->state == CLIENT_WAITING) {
			count++;
		}
	}

	return !getrlimit(RLIMIT_NOFILE, &limit) && count >= limit.rlim_cur / 2;
}

static void client_process(struct server *server, struct client *client)
{
	size_t offset, len;

	int complete = ocre_ipc_frame_decode(client->rx, client->rx_len, &offset, &len);
	if (complete == 0) {
		return;
	}

	/* There must be nothing after the request */

	if (complete < 0 || client->rx_len > offset + len) {
		ocred_server_respond_result(client, 0, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	struct ocre_ipc_request request;

	enum ocre_ipc_error error = ocre_ipc_request_decode(client->rx + offset, len, &request);
	if (error) {
		ocred_server_respond_result(client, request.command, error, 0);
	} else if ((request.command == OCRE_IPC_CONTAINER_START || request.command == OCRE_IPC_CONTAINER_WAIT) &&
		   too_many_waiting(server)) {
		fprintf(stderr, "Too many clients are waiting for containers\n");
		ocred_server_respond_result(client, request.command, OCRE_IPC_ERROR_FAILED, 0);
	} else {
		client->command = request.command;
		server->request(client, &request);
	}

	ocre_ipc_request_clear(&request);

	/* If they were needed, they have already been duplicated */

	client_close_fds(client);
}

static void client_receive(struct server *server, struct client *client)
{
	uint8_t chunk[RECEIVE_CHUNK_SIZE];

	ssize_t n = ocre_ipc_receive(client->socket, chunk, sizeof(chunk), client->fds, &client->fd_count);
	if (n < 0 && errno == EAGAIN) {
		return;
	}

	if (n < 0 && errno == EPROTO) {
		fprintf(stderr, "Got more than %d file descriptors\n", OCRE_IPC_STDIO_COUNT);
		ocred_server_respond_result(client, 0, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	if (n <= 0) {
		client_close(client);
		return;
	}

	uint8_t *rx = realloc(client->rx, client->rx_len + n);
	if (!rx) {
		fprintf(stderr, "Failed to allocate memory for request\n");
		client_close(client);
		return;
	}

	memcpy(rx + client->rx_len, chunk, n);
	client->rx = rx;
	client->rx_len += n;

	client_process(server, client);
}

static void client_event(struct server *server, struct client *client, int64_t now, short revents)
{
	switch (client->state) {
		case CLIENT_RECEIVING:
			if (revents) {
				client_receive(server, client);
			} else if (now >= client->deadline) {
				client_close(client);
			}
			break;
		case CLIENT_SENDING:
			if (revents) {
				client_send(client);
			} else if (now >= client->deadline) {
				client_close(client);
			}
			break;
		case CLIENT_WAITING:
			if (revents) {
				server->disconnected(client);
				client_close(client);
			}
			break;
		case CLIENT_CLOSED:
			break;
	}
}

int ocred_server_add_client(struct server *server, int socket)
{
	struct client *client = calloc(1, sizeof(struct client));
	if (!client) {
		fprintf(stderr, "Failed to allocate memory for client\n");
		return -1;
	}

	/* As the ones that are accepted: a client that does not read must not block the others */

	fcntl(socket, F_SETFL, fcntl(socket, F_GETFL) | O_NONBLOCK);

	client->socket = socket;
	client->state = CLIENT_RECEIVING;
	client->deadline = ocred_server_now() + CLIENT_TIMEOUT_MS;

	LL_APPEND(server->clients, client);

	return 0;
}

static void accept_client(struct server *server, int64_t now)
{
	int s = accept4(server->listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
	if (s < 0) {
		if (errno != EAGAIN && errno != EINTR && errno != ECONNABORTED) {
			/* Probably out of file descriptors. Avoid a busy loop. */

			perror("accept");
			server->accept_after = now + ACCEPT_RETRY_MS;
		}
		return;
	}

	if (ocred_server_add_client(server, s)) {
		close(s);
	}
}

static int64_t earliest(int64_t a, int64_t b)
{
	return a < b ? a : b;
}

/* Get an array with room for all the clients, the listener, and others */
static struct pollfd *get_pfds(struct server *server, size_t other_count)
{
	size_t size = 0;
	const struct client *client;

	LL_COUNT(server->clients, client, size);
	size += 1 + other_count;

	if (size > server->pfds_size) {
		struct pollfd *pfds = realloc(server->pfds, size * sizeof(struct pollfd));
		if (!pfds) {
			return NULL;
		}

		server->pfds = pfds;
		server->pfds_size = size;
	}

	return server->pfds;
}

static short get_events(const struct client *client)
{
	switch (client->state) {
		case CLIENT_RECEIVING:
			return POLLIN;
		case CLIENT_SENDING:
			return POLLOUT;
		default:
			/* We only want to know if it disconnects, and this is always reported. Do not use POLLIN,
			 * because the client is allowed to shut down its side of the connection after the request.
			 */
			return 0;
	}
}

void ocred_server_process(struct server *server, const struct pollfd *others, size_t other_count, int64_t wakeup)
{
	nfds_t count = 1;
	size_t active = 0;
	struct client *client;
	int64_t now = ocred_server_now();

	struct pollfd *pfds = get_pfds(server, other_count);
	if (!pfds) {
		fprintf(stderr, "Failed to allocate memory for poll\n");
		usleep(ACCEPT_RETRY_MS * 1000);
		return;
	}

	LL_FOREACH(server->clients, client)
	{
		if (client->state == CLIENT_RECEIVING || client->state == CLIENT_SENDING) {
			wakeup = earliest(wakeup, client->deadline);
			active++;
		}

		pfds[count++] = (struct pollfd){.fd = client->socket, .events = get_events(client)};
	}

	for (size_t i = 0; i < other_count; i++) {
		pfds[count++] = others[i];
	}

	/* A negative file descriptor is ignored by poll() */

	bool accepting = server->listener >= 0 && active < MAX_ACTIVE_CLIENTS;

	if (accepting && now < server->accept_after) {
		accepting = false;
		wakeup = earliest(wakeup, server->accept_after);
	}

	pfds[0] = (struct pollfd){.fd = accepting ? server->listener : -1, .events = POLLIN};

	struct timespec timeout = {0};
	if (wakeup != INT64_MAX && wakeup > now) {
		timeout.tv_sec = (wakeup - now) / 1000;
		timeout.tv_nsec = (wakeup - now) % 1000 * 1000000;
	}

	int rc = ppoll(pfds, count, wakeup != INT64_MAX ? &timeout : NULL, server->wait_mask);
	if (rc < 0) {
		if (errno != EINTR) {
			perror("ppoll");
		}
		return;
	}

	now = ocred_server_now();

	/* The clients go first, because the order in the list has to match with pfds */

	nfds_t i = 1;
	LL_FOREACH(server->clients, client)
	{
		client_event(server, client, now, pfds[i++].revents);
	}

	if (pfds[0].revents) {
		accept_client(server, now);
	}

	free_closed_clients(server);
}

void ocred_server_drain(struct server *server)
{
	int64_t deadline = ocred_server_now() + DRAIN_TIMEOUT_MS;

	/* The first time, only check if there is someone to accept */

	ocred_server_process(server, NULL, 0, 0);

	while (server->clients && ocred_server_now() < deadline) {
		ocred_server_process(server, NULL, 0, deadline);
	}
}
