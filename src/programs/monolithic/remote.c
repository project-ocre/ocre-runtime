/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ipc/address.h>
#include <ocre/ipc/key.h>
#include <ocre/ipc/tcp.h>
#include <ocre/platform/config.h>
#include <ocre/platform/event.h>
#include <ocre/platform/local.h>
#include <ocre/platform/log.h>

#include "../common/bridge.h"
#include "remote.h"
#include "server.h"

LOG_MODULE_REGISTER(ocre_remote, CONFIG_OCRE_LOG_LEVEL);

#define PLACES	       CONFIG_OCRE_REMOTE_MAX_CLIENTS

/* If poll() fails, for example because there is no memory */
#define RETRY_DELAY_US 100000

struct client {
	struct ocre_bridge *bridge; /* NULL if this place is free */
	struct ocre_bridge_ops ops;
	char address[INET6_ADDRSTRLEN];
	bool closing; /* It gets no other answer after the current one */
#ifndef CONFIG_OCRE_REMOTE_WITHOUT_KEY
	struct ocre_platform_tls_key key;
#endif
};

/* On NuttX, these keep their values after the program ends, so they are initialized each time that it starts */
static struct client clients[PLACES];
static const char *server_path;
static int listener = -1;
static int wake;
static pthread_t thread;
static volatile bool stopping;

/* How much of a stream of a client can wait for the other side, on Zephyr */
#define STREAM_SIZE 256

static int64_t get_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int connect_server(void *arg)
{
	(void)arg;

	return ocre_platform_local_connect(server_path);
}

static int open_pipe(void *arg, int ends[2], bool terminal)
{
	(void)arg;
	(void)terminal; /* The output of a container comes at once anyway */

	return ocre_platform_local_pipe(ends, STREAM_SIZE);
}

static void print_client(void *arg, enum ocre_platform_tls_status status)
{
	const struct client *client = arg;

	/* Not the name of its key: without the right key, it can be anything */

	if (status == OCRE_PLATFORM_TLS_READY) {
		LOG_INF("A client has connected from %s", client->address);
	} else {
		LOG_WRN("Refused a client from %s: %s", client->address,
			status == OCRE_PLATFORM_TLS_REFUSED  ? "it has no valid key"
			: status == OCRE_PLATFORM_TLS_NO_TLS ? "it does not use a key"
							     : "it did not finish the encryption");
	}
}

#ifdef CONFIG_OCRE_REMOTE_WITHOUT_KEY

static struct ocre_platform_tls *open_tls(int s, struct client *client)
{
	(void)s;
	(void)client;

	return NULL;
}

static void forget_key(struct client *client)
{
	(void)client;
}

static bool is_allowed(void *arg)
{
	(void)arg;

	return true;
}

static bool needs_tls(void)
{
	return false;
}

static int check_key_file(struct ocre_error *error)
{
	(void)error;

	return 0;
}

static bool has_key_file(void)
{
	return true;
}

#else

/* Returns the result of the function, and tells the user why the file cannot be used */
static int check_result(int rc, struct ocre_error *error)
{
	if (rc < 0) {
		LOG_ERR("%s", error->text);
		ocre_error_clear(error);
	}

	return rc;
}

/* The file is read each time. So a key that was removed does not work anymore, without a restart. */
static int find_key(void *arg, const char *name, struct ocre_platform_tls_key *key)
{
	struct client *client = arg;
	struct ocre_error error = {0};
	const int rc = check_result(ocre_ipc_key_read(CONFIG_OCRE_REMOTE_KEY_FILE, name, key, &error), &error);

	client->key = *key;

	return rc;
}

/* The same for a client that is already connected */
static bool is_allowed(void *arg)
{
	const struct client *client = arg;
	struct ocre_error error = {0};

	return !check_result(ocre_ipc_key_check(CONFIG_OCRE_REMOTE_KEY_FILE, &client->key, &error), &error);
}

static struct ocre_platform_tls *open_tls(int s, struct client *client)
{
	return ocre_platform_tls_open(s, NULL, find_key, client);
}

static void forget_key(struct client *client)
{
	ocre_ipc_key_clear(&client->key);
}

static bool needs_tls(void)
{
	return true;
}

static int check_key_file(struct ocre_error *error)
{
	return ocre_ipc_key_read(CONFIG_OCRE_REMOTE_KEY_FILE, NULL, NULL, error);
}

/* Our firmware has the remote control, and most users never create the file. So this is not an error. */
static bool has_key_file(void)
{
	struct stat st;

	if (stat(CONFIG_OCRE_REMOTE_KEY_FILE, &st) && errno == ENOENT) {
		fprintf(stderr, "The remote control is off, because there is no file '%s'\n",
			CONFIG_OCRE_REMOTE_KEY_FILE);
		return false;
	}

	return true;
}

#endif

/* Returns false if we have to wait before the next try */
static bool accept_client(struct client *client)
{
	struct sockaddr_storage address;
	socklen_t len = sizeof(address);
	struct ocre_platform_tls *tls = NULL;

	const int s = accept(listener, (struct sockaddr *)&address, &len);
	if (s < 0) {
		return errno == EAGAIN || errno == EINTR || errno == ECONNABORTED;
	}

	const void *number = address.ss_family == AF_INET6 ? (void *)&((struct sockaddr_in6 *)&address)->sin6_addr
							   : (void *)&((struct sockaddr_in *)&address)->sin_addr;

	if (!inet_ntop(address.ss_family, number, client->address, sizeof(client->address))) {
		strcpy(client->address, "?");
	}

	ocre_ipc_tcp_prepare(s);

	if (needs_tls()) {
		tls = open_tls(s, client);
	}

	client->ops = (struct ocre_bridge_ops){
		.connect = connect_server,
		.open_pipe = open_pipe,
		.checked = print_client,
		.is_allowed = is_allowed,
		.arg = client,
	};

	client->closing = false;

	if (tls || !needs_tls()) {
		client->bridge = ocre_bridge_create(&client->ops, s, tls, NULL, get_time_ms());
	}

	if (!client->bridge) {
		LOG_ERR("Not enough memory for a client from %s", client->address);
		close(s);
	}

	return true;
}

/* Get the one of the two that waits for the next request for a longer time. The first one can be NULL. */
static struct client *get_longer_idle(struct client *a, struct client *b)
{
	const int64_t since = ocre_bridge_get_idle_since(b->bridge);

	if (since == INT64_MAX) {
		return a;
	}

	return a && ocre_bridge_get_idle_since(a->bridge) <= since ? a : b;
}

static void free_client(struct client *client)
{
	ocre_bridge_destroy(client->bridge);
	client->bridge = NULL;
	forget_key(client);
}

/* Do not take another request from this client */
static void close_client(struct client *client, int64_t now)
{
	client->closing = true;

	if (!ocre_bridge_end(client->bridge, now)) {
		free_client(client);
	}
}

/* Wait until something happens, and take care of it. Returns false when there is nothing more to do. */
static bool process(void)
{
	bool active = false;
	struct client *free_place = NULL;
	struct client *idle = NULL;
	bool closing = false;
	int64_t deadline = INT64_MAX;
	struct pollfd pfds[2 + PLACES * OCRE_BRIDGE_PFDS];

	const bool end = stopping;
	const int64_t now = get_time_ms();

	for (int i = 0; i < PLACES; i++) {
		struct pollfd *own = &pfds[2 + i * OCRE_BRIDGE_PFDS];

		if (end && clients[i].bridge && !clients[i].closing) {
			close_client(&clients[i], now);
		}

		if (clients[i].bridge) {
			closing |= clients[i].closing;
			idle = get_longer_idle(idle, &clients[i]);

			const int64_t next = ocre_bridge_get_events(clients[i].bridge, own, now);

			deadline = next < deadline ? next : deadline;
			active = true;
		} else {
			free_place = &clients[i];

			for (int j = 0; j < OCRE_BRIDGE_PFDS; j++) {
				own[j] = (struct pollfd){.fd = -1};
			}
		}
	}

	if (end && !active) {
		return false;
	}

	/* One at a time: it is maybe enough */

	idle = closing ? NULL : idle;

	/* If there is no place, new clients have to wait, unless a client only keeps its connection for later */

	pfds[0] = (struct pollfd){.fd = (free_place || idle) && !end ? listener : -1, .events = POLLIN};
	pfds[1] = (struct pollfd){.fd = end ? -1 : wake, .events = POLLIN};

	const int64_t left = deadline == INT64_MAX ? -1 : deadline - get_time_ms();
	const int timeout = deadline == INT64_MAX ? -1 : left < 0 ? 0 : left > INT_MAX ? INT_MAX : (int)left;

	if (poll(pfds, sizeof(pfds) / sizeof(pfds[0]), timeout) < 0) {
		usleep(RETRY_DELAY_US);

		for (size_t i = 0; i < sizeof(pfds) / sizeof(pfds[0]); i++) {
			pfds[i].revents = 0;
		}
	}

	for (int i = 0; i < PLACES; i++) {
		if (clients[i].bridge &&
		    !ocre_bridge_handle(clients[i].bridge, &pfds[2 + i * OCRE_BRIDGE_PFDS], get_time_ms())) {
			free_client(&clients[i]);
		}
	}

	if (pfds[1].revents) {
		ocre_platform_event_drain(wake);
	}

	if (pfds[0].revents && !free_place) {
		/* It could be gone, or have sent a request in the meantime. Then look again. */

		if (idle->bridge && ocre_bridge_get_idle_since(idle->bridge) != INT64_MAX) {
			close_client(idle, get_time_ms());
		}

		return true;
	}

	/* Without memory, the listener stays ready, and nothing else would run */

	if (pfds[0].revents && !accept_client(free_place)) {
		usleep(RETRY_DELAY_US);
	}

	return true;
}

static void *remote_thread(void *arg)
{
	(void)arg;

	while (process()) {
	}

	return NULL;
}

static int start(struct ocre_ipc_address *address, struct ocre_error *error)
{
	if (check_key_file(error)) {
		return -1;
	}

	const int s = ocre_ipc_tcp_listen(address, error);
	if (s < 0) {
		return -1;
	}

	memset(clients, 0, sizeof(clients));
	stopping = false;
	wake = ocre_platform_event_create();
	listener = s;

	if (wake < 0 || ocred_create_thread(&thread, remote_thread, NULL)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

		if (wake >= 0) {
			close(wake);
		}

		close(listener);
		listener = -1;
		return -1;
	}

	return 0;
}

void ocred_remote_start(const char *path)
{
	struct ocre_error error = {0};
	struct ocre_ipc_address address;

	server_path = path;
	listener = -1;

	if (!has_key_file()) {
		return;
	}

	if (ocre_ipc_address_parse(CONFIG_OCRE_REMOTE_ADDRESS, &address, &error) || start(&address, &error)) {
		fprintf(stderr, "There is no remote control: %s\n", error.text);
		ocre_error_clear(&error);
		return;
	}

	fprintf(stderr, "The remote control listens on port %s of '%s'\n", address.port, address.host);

	if (!needs_tls()) {
		fprintf(stderr, "Warning: there is no key, so everybody who can reach it can control this device\n");
	}
}

void ocred_remote_stop(void)
{
	if (listener < 0) {
		return;
	}

	stopping = true;
	ocre_platform_event_raise(wake);
	pthread_join(thread, NULL);
	close(wake);
	close(listener);
	listener = -1;
}
