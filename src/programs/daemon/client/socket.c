/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/ipc/address.h>
#include <ocre/ipc/remote.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/fork.h>

#include "connection.h"

/** Environment variable with the address of the daemon */
#define ADDRESS_ENV	      "OCRE_SOCKET"

/** Environment variable to connect to a TCP address without a key. Its value is 1. */
#define ALLOW_WITHOUT_KEY_ENV "OCRE_ALLOW_TCP_WITHOUT_KEY"

/** Environment variable with the path of the file with our key, for a TCP address */
#define KEY_FILE_ENV	      "OCRE_KEY_FILE"

struct connection {
	struct connection *next;
	char *key_file; /**< NULL if there is none */
	char *text;	/**< The address, as the user has written it */
	struct ocre_ipc_address address;

	/* Between two requests, we keep one connection. If threads send requests at the same time, each one needs its
	 * own. The mutex is for these.
	 */
	pid_t pid; /* The process that it belongs to */
	int idle;  /* A local one, or negative */
	struct ocre_ipc_remote *idle_remote;
};

static bool verbose;

/* All the contexts of this program. There is one mutex for all of them, because it has to be locked during a fork(). */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static struct connection *connections;
static bool prepared;

/* How many times this process was copied */
static unsigned int fork_count;

static void close_idle(int idle, struct ocre_ipc_remote *remote, bool is_ours)
{
	if (idle >= 0) {
		if (is_ours) {
			/* Another process can still have a copy */

			shutdown(idle, SHUT_RDWR);
		}

		close(idle);
	}

	ocre_ipc_remote_close(remote, is_ours);
}

/* The mutex must be locked. After a fork(), our parent still uses the connection. */
static void leave_to_parent(struct connection *connection)
{
	if (connection->pid != getpid()) {
		close_idle(connection->idle, connection->idle_remote, false);
		connection->pid = getpid();
		connection->idle = -1;
		connection->idle_remote = NULL;
	}
}

static void lock(void)
{
	pthread_mutex_lock(&mutex);
}

static void unlock(void)
{
	pthread_mutex_unlock(&mutex);
}

static void prepare_fork(void)
{
	lock();
	fork_count++;
}

/* A new process does not have to use Ocre at all. If it kept a copy of the connection, the daemon would not notice that
 * its parent is gone, and a container of the parent would go on.
 */
static void forget_connections(void)
{
	for (struct connection *connection = connections; connection; connection = connection->next) {
		leave_to_parent(connection);
	}

	unlock();
}

static int add_connection(struct connection *connection)
{
	lock();

	if (!prepared) {
		prepared = !ocre_platform_at_fork(prepare_fork, unlock, forget_connections);
	}

	const int rc = prepared ? 0 : -1;

	if (!rc) {
		connection->next = connections;
		connections = connection;
	}

	unlock();

	return rc;
}

static void remove_connection(const struct connection *connection)
{
	lock();

	for (struct connection **link = &connections; *link; link = &(*link)->next) {
		if (*link == connection) {
			*link = connection->next;
			break;
		}
	}

	unlock();
}

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *error)
{
	/* The working directory is set by the daemon */

	(void)workdir;

	const char *key_file = getenv(KEY_FILE_ENV);
	const char *allow = getenv(ALLOW_WITHOUT_KEY_ENV);
	const char *text = getenv(ADDRESS_ENV);
	if (!text || text[0] == '\0') {
		text = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	struct connection *connection = calloc(1, sizeof(struct connection));
	if (!connection) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	connection->pid = getpid();
	connection->idle = -1;
	connection->text = strdup(text);

	if (!connection->text || add_connection(connection)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		ocre_connection_close(connection);
		return NULL;
	}

	if (ocre_ipc_address_parse(connection->text, &connection->address, error)) {
		ocre_connection_close(connection);
		return NULL;
	}

	if (!connection->address.path && key_file && key_file[0] != '\0') {
		connection->key_file = strdup(key_file);

		if (!connection->key_file) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			ocre_connection_close(connection);
			return NULL;
		}

		return connection;
	}

	if (!connection->address.path && !ocre_ipc_address_is_loopback(&connection->address) &&
	    (!allow || strcmp(allow, "1"))) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Everybody in the network could read and change what goes to '%s'. Use -K KEY_FILE. If "
			       "you do not want a key, use --allow-tcp-without-key",
			       text);
		ocre_connection_close(connection);
		return NULL;
	}

	return connection;
}

/* Take the connection that nobody uses now, if there is one. Returns what give_idle() needs. */
static unsigned int take_idle(struct connection *connection, int *idle, struct ocre_ipc_remote **remote)
{
	lock();
	leave_to_parent(connection);
	*idle = connection->idle;
	*remote = connection->idle_remote;
	connection->idle = -1;
	connection->idle_remote = NULL;

	const unsigned int count = fork_count;

	unlock();

	return count;
}

/* Keep it for the next request, unless another thread was faster. If there was a fork() during the request, the new
 * process has a copy that it does not know. So do not use this one again.
 */
static void give_idle(struct connection *connection, int idle, struct ocre_ipc_remote *remote, unsigned int count)
{
	lock();

	if (connection->idle < 0 && !connection->idle_remote && count == fork_count) {
		connection->idle = idle;
		connection->idle_remote = remote;
		idle = -1;
		remote = NULL;
	}

	unlock();
	close_idle(idle, remote, true);
}

void ocre_connection_close(struct connection *connection)
{
	remove_connection(connection);
	close_idle(connection->idle, connection->idle_remote, connection->pid == getpid());
	free(connection->key_file);
	free(connection->text);
	free(connection);
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	if (verbose) {
		const char *id = ocre_ipc_get(request, "id");

		fprintf(stderr, "Request to '%s': %s (id=%s)\n", connection->text,
			ocre_ipc_get_info(request->request)->name, id ? id : "none");
	}

	int idle;
	struct ocre_ipc_remote *remote;
	const char *path = connection->address.path;

	const unsigned int count = take_idle(connection, &idle, &remote);

	const int rc = path ? ocre_ipc_call(path, &idle, request, fds, wait, answer, error)
			    : ocre_ipc_remote_call(&connection->address, connection->key_file, &remote, request, fds,
						   wait, answer, error);

	give_idle(connection, idle, remote, count);

	if (verbose && !rc) {
		fprintf(stderr, "Response: %s\n", answer->error ? "error" : "ok");
	}

	return rc;
}

bool ocre_connection_is_private(const struct connection *connection)
{
	return connection->address.path || connection->key_file || ocre_ipc_address_is_loopback(&connection->address);
}

bool ocre_connection_is_local(const struct connection *connection)
{
	return connection->address.path != NULL;
}

void ocre_connection_set_verbose(void)
{
	verbose = true;
}
