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
#define MAX_ACTIVE_CLIENTS  128
#define LISTEN_BACKLOG	    16
#define RECEIVE_CHUNK_SIZE  4096
#define CLIENT_TIMEOUT_MS   10000
#define ACCEPT_RETRY_MS	    100
#define KILL_RETRY_MS	    50
#define DRAIN_TIMEOUT_MS    1000
#define SHUTDOWN_TIMEOUT_MS 5000
#define LOCK_RETRY_MS	    10
#define LOCK_TIMEOUT_MS	    5000

static volatile sig_atomic_t stop_requested = 0;

/* Only for the signal handler */
static int stop_fd = -1;

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void ocred_server_stop(void)
{
	int saved_errno = errno;

	stop_requested = 1;

	if (stop_fd >= 0) {
		/* If this fails, the pipe is full, and the main thread is going to wake up anyway */

		ssize_t rc = write(stop_fd, "", 1);
		(void)rc;
	}

	errno = saved_errno;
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

static void terminate(int signum)
{
	(void)signum;

	ocred_server_stop();
}

void ocred_server_setup_signals(void)
{
	/* The second signal is not handled, so it is always possible to interrupt the shutdown */

	struct sigaction action = {
		.sa_handler = terminate,
		.sa_flags = SA_RESETHAND,
	};

	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);

	/* The clients, and the pipes they give to the containers, can be closed at any time */

	signal(SIGPIPE, SIG_IGN);

	/* The containers can use the terminal of the clients. Do not stop the daemon if it was started in the
	 * background of the same terminal.
	 */

	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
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

	int64_t deadline = now_ms() + LOCK_TIMEOUT_MS;

	while (flock(fd, LOCK_EX | LOCK_NB)) {
		if ((errno != EWOULDBLOCK && errno != EINTR) || stop_requested || now_ms() >= deadline) {
			fprintf(stderr, "Failed to lock directory '%s': %s\n", directory, strerror(errno));
			close(fd);
			return -1;
		}

		usleep(LOCK_RETRY_MS * 1000);
	}

	return fd;
}

static int listen_locked(struct server *server, const char *path, const struct sockaddr_un *address)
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
	 * daemon. So only allow the same user.
	 */

	mode_t old_umask = umask(0177);
	int rc = bind(server->listener, (const struct sockaddr *)address, sizeof(*address));
	int bind_errno = errno;
	umask(old_umask);

	if (rc) {
		fprintf(stderr, "Failed to bind socket '%s': %s\n", path, strerror(bind_errno));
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

int ocred_server_listen(struct server *server, const char *path)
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

	int rc = listen_locked(server, path, &address);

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

static void client_free(struct server *server, struct client *client)
{
	LL_DELETE(server->clients, client);

	client_close_fds(client);
	close(client->socket);
	free(client->rx);
	free(client->tx);
	free(client);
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

void ocred_server_respond(struct server *server, struct client *client, const struct ocre_ipc_response *response)
{
	if (server->verbose || response->error) {
		fprintf(stderr, "Response: command=%u error=%u (%s) result=%d\n", response->command, response->error,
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

	client->container = NULL;
	client->state = CLIENT_SENDING;
	client->deadline = now_ms() + CLIENT_TIMEOUT_MS;

	client_send(client);
}

void ocred_server_respond_result(struct server *server, struct client *client, uint32_t command, uint32_t error,
				 int32_t result)
{
	const struct ocre_ipc_response response = {.command = command, .error = error, .result = result};

	ocred_server_respond(server, client, &response);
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
		if (client->state == CLIENT_WAIT_START || client->state == CLIENT_WAIT_EXIT) {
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
		ocred_server_respond_result(server, client, 0, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	struct ocre_ipc_request request;

	enum ocre_ipc_error error = ocre_ipc_request_decode(client->rx + offset, len, &request);
	if (error) {
		ocred_server_respond_result(server, client, request.command, error, 0);
	} else if ((request.command == OCRE_IPC_CONTAINER_START || request.command == OCRE_IPC_CONTAINER_WAIT) &&
		   too_many_waiting(server)) {
		fprintf(stderr, "Too many clients are waiting for containers\n");
		ocred_server_respond_result(server, client, request.command, OCRE_IPC_ERROR_FAILED, 0);
	} else {
		ocred_handle_request(server, client, &request);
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
		ocred_server_respond_result(server, client, 0, OCRE_IPC_ERROR_MALFORMED, 0);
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

static void client_disconnected(struct server *server, struct client *client)
{
	if (client->state == CLIENT_WAIT_START && !ocre_container_is_detached(client->container->handle)) {
		if (server->verbose) {
			fprintf(stderr, "Client is gone. Killing container '%s'\n",
				ocre_container_get_id(client->container->handle));
		}

		client->container->must_kill = true;
	}

	client_close(client);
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
		case CLIENT_WAIT_START:
		case CLIENT_WAIT_EXIT:
			if (revents) {
				client_disconnected(server, client);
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

	client->socket = socket;
	client->state = CLIENT_RECEIVING;
	client->deadline = now_ms() + CLIENT_TIMEOUT_MS;

	/* At the end, because this can be called while iterating */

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

/* Get an array with room for all the clients, the wake up pipe and the listener */
static struct pollfd *get_pfds(struct server *server)
{
	size_t size = 0;
	const struct client *client;

	LL_COUNT(server->clients, client, size);
	size += 2;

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

static void process_events(struct server *server, bool accepting, int64_t wakeup)
{
	nfds_t count = 2;
	size_t active = 0;
	struct client *client, *tmp;
	int64_t now = now_ms();

	struct pollfd *pfds = get_pfds(server);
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

	pfds[0] = (struct pollfd){.fd = server->wake[0], .events = POLLIN};

	/* A negative file descriptor is ignored by poll() */

	accepting = accepting && active < MAX_ACTIVE_CLIENTS;

	if (accepting && now < server->accept_after) {
		accepting = false;
		wakeup = earliest(wakeup, server->accept_after);
	}

	pfds[1] = (struct pollfd){.fd = accepting ? server->listener : -1, .events = POLLIN};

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

	now = now_ms();

	/* The clients go first, because the order in the list has to match with pfds */

	nfds_t i = 2;
	LL_FOREACH(server->clients, client)
	{
		client_event(server, client, now, pfds[i++].revents);
	}

	if (pfds[0].revents) {
		char buffer[64];

		while (read(server->wake[0], buffer, sizeof(buffer)) > 0) {
		}

		ocred_containers_process_events(server);
	}

	if (pfds[1].revents) {
		accept_client(server, now);
	}

	LL_FOREACH_SAFE(server->clients, client, tmp)
	{
		if (client->state == CLIENT_CLOSED) {
			client_free(server, client);
		}
	}
}

void ocred_server_run(struct server *server)
{
	stop_fd = server->wake[1];

	/* If it is only for one container, there is nothing else to do if nobody has started it */

	while (!stop_requested && !(server->exited && !server->clients && !ocred_containers_running(server))) {
		bool pending = ocred_containers_kill_pending(server);

		process_events(server, true, pending ? now_ms() + KILL_RETRY_MS : INT64_MAX);
	}

	/* Stop all the containers. The ones waiting for them will still get a response. */

	int64_t deadline = now_ms() + SHUTDOWN_TIMEOUT_MS;

	while (ocred_containers_running(server) && now_ms() < deadline) {
		/* Every time, because clients that are already connected can still start containers */

		ocred_containers_kill_all(server);

		bool pending = ocred_containers_kill_pending(server);

		process_events(server, false, pending ? now_ms() + KILL_RETRY_MS : deadline);
	}

	stop_fd = -1;
}

void ocred_server_drain(struct server *server)
{
	int64_t deadline = now_ms() + DRAIN_TIMEOUT_MS;

	/* The first time, only check if there is someone to accept */

	process_events(server, true, 0);

	while (server->clients && now_ms() < deadline) {
		process_events(server, true, deadline);
	}
}

void ocred_server_close(struct server *server)
{
	struct client *client, *tmp;

	LL_FOREACH_SAFE(server->clients, client, tmp)
	{
		client_free(server, client);
	}

	free(server->pfds);
	server->pfds = NULL;
	server->pfds_size = 0;
}
