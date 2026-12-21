/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/config.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/log.h>

#include "../../ocre/ocre.h"
#include "../../ocre/util/container_directory.h"
#include "../../ocre/util/names.h"
#include "../../ocre/util/string_array.h"
#include "../common/process.h"
#include "../common/store.h"
#include "../daemon/client/connection.h"
#include "../daemon/ocred/server.h"

/*
 * There is no daemon to serve the requests of the client. If the container has a process, it gets them. If not, the
 * container is not running, and all that there is to know about it is in its directory.
 */

#define RANDOM_ID_RETRY_COUNT 100

/* How long to wait for a process that is starting or ending */
#define RETRY_INTERVAL_US     2000
#define RETRY_COUNT	      (30 * 1000000 / RETRY_INTERVAL_US)

struct connection {
	char *workdir;
	char *containers_dir;
	int lock;
};

struct connection *ocre_connection_open(const char *workdir)
{
	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
	}

	struct connection *connection = calloc(1, sizeof(struct connection));
	if (!connection) {
		fprintf(stderr, "Failed to allocate memory for connection\n");
		return NULL;
	}

	connection->lock = -1;

	/* The messages go to the user, so only use them for errors. This is also for the processes of the containers.
	 */

	__ocre_log_level = 1;

	if (ocred_server_reserve_stdio() || ocre_populate_context_workdir(workdir)) {
		goto error;
	}

	connection->workdir = realpath(workdir, NULL);
	if (!connection->workdir) {
		fprintf(stderr, "Failed to get the path of '%s': %s\n", workdir, strerror(errno));
		goto error;
	}

	connection->containers_dir = ocre_store_path(connection->workdir, "containers");
	if (!connection->containers_dir) {
		goto error;
	}

	/* Other processes like us can use the directory at the same time, but not the daemon */

	connection->lock = ocre_platform_lock_directory(connection->workdir, true);
	if (connection->lock < 0) {
		fprintf(stderr, "Failed to lock working directory '%s': %s\n", workdir,
			errno == EBUSY ? "it is in use by a daemon" : strerror(errno));
		goto error;
	}

	return connection;

error:
	ocre_connection_close(connection);

	return NULL;
}

void ocre_connection_close(struct connection *connection)
{
	ocre_platform_unlock_directory(connection->lock);
	free(connection->containers_dir);
	free(connection->workdir);
	free(connection);
}

/* Create the directory of a container. This claims the ID, so it is the only thing that must be atomic. */
static char *create_directory(const struct connection *connection, const char *id, char *random_id, size_t size)
{
	for (int i = 0; i < RANDOM_ID_RETRY_COUNT; i++) {
		if (!id) {
			uint32_t number;

			if (getrandom(&number, sizeof(number), 0) != sizeof(number)) {
				perror("getrandom");
				return NULL;
			}

			snprintf(random_id, size, "%07x", number >> 4);
		}

		char *path = ocre_store_path(connection->containers_dir, id ? id : random_id);
		if (!path || !mkdir(path, 0700)) {
			return path;
		}

		if (id || errno != EEXIST) {
			struct store_entry entry;
			int error = errno;

			if (error == EEXIST && !ocre_store_open(connection->containers_dir, id, &entry)) {
				fprintf(stderr, "Container with ID '%s' already exists\n", id);
				ocre_store_close(&entry);
			} else {
				fprintf(stderr, "Failed to create '%s': %s%s\n", path, strerror(error),
					error == EEXIST ? ", but it is not a container. Remove it first." : "");
			}

			free(path);
			return NULL;
		}

		free(path);
	}

	fprintf(stderr, "Failed to generate random container ID\n");

	return NULL;
}

static void create(const struct connection *connection, const struct ocre_ipc_request *request,
		   struct ocre_ipc_response *response)
{
	char random_id[8];
	const char *id = request->id ? request->id : random_id;
	const struct ocre_container_config config = ocred_get_config(request);

	response->error = OCRE_IPC_ERROR_FAILED;

	if (ocre_util_check_names(request->image, request->id)) {
		return;
	}

	if (ocre_util_string_array_lookup((const char **)request->capabilities, "ocre:api")) {
		fprintf(stderr, "The 'ocre:api' capability needs the containers to be in the same process. Use the "
				"Ocre daemon instead.\n");
		return;
	}

	char *dir = create_directory(connection, request->id, random_id, sizeof(random_id));
	if (!dir) {
		return;
	}

	response->string = strdup(id);

	if (response->string && !ocre_process_check(connection->workdir, id, &config) &&
	    !ocre_store_write_config(dir, &config)) {
		response->error = OCRE_IPC_OK;
	} else if (ocre_util_remove_container_directory(dir)) {
		fprintf(stderr, "Failed to remove '%s'\n", dir);
	}

	free(dir);
}

static void list(const struct connection *connection, const struct ocre_ipc_request *request,
		 struct ocre_ipc_response *response)
{
	response->result = ocre_store_list(connection->containers_dir, &response->strings);

	if (response->result < 0) {
		response->error = OCRE_IPC_ERROR_FAILED;
	} else if (request->command == OCRE_IPC_GET_CONTAINERS && response->result > request->max_size) {
		response->result = request->max_size;
	}
}

/* Check if the container is still running. If not, its process is about to end. */
static bool is_running(int s, char *id)
{
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_GET_STATUS, .id = id};

	bool running =
		!ocre_ipc_exchange(s, &request, NULL, 0, &response) && !response.error &&
		(response.result == OCRE_CONTAINER_STATUS_RUNNING || response.result == OCRE_CONTAINER_STATUS_PAUSED);

	ocre_ipc_response_clear(&response);

	return running;
}

/* Either connect to the process of a container, or make sure that there is none, by getting the lock */
static enum ocre_ipc_error find(const struct connection *connection, const struct ocre_ipc_request *request,
				struct store_entry *entry, int *s)
{
	char control[64];

	/* The process of a container never gets these */

	const bool exclusive =
		request->command == OCRE_IPC_CONTAINER_START || request->command == OCRE_IPC_REMOVE_CONTAINER;

	for (int i = 0; i < RETRY_COUNT; i++) {
		*s = -1;

		if (!request->id || ocre_store_open(connection->containers_dir, request->id, entry)) {
			return OCRE_IPC_ERROR_NOT_FOUND;
		}

		if (!ocre_store_lock(entry, exclusive)) {
			return OCRE_IPC_OK;
		}

		snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry->dir);

		*s = ocre_ipc_connect(control);
		if (*s >= 0 && !exclusive) {
			return OCRE_IPC_OK;
		}

		ocre_store_close(entry);

		if (*s >= 0) {
			bool running = is_running(*s, request->id);

			close(*s);

			if (running) {
				fprintf(stderr, "Container '%s' is running\n", request->id);
				return OCRE_IPC_ERROR_FAILED;
			}
		}

		usleep(RETRY_INTERVAL_US);
	}

	fprintf(stderr, "Container '%s' is in use\n", request->id);

	return OCRE_IPC_ERROR_FAILED;
}

/* Start the process of a container, and send the request to it */
static int start(const struct connection *connection, struct store_entry *entry, const struct ocre_ipc_request *request,
		 const int *fds, size_t fd_count, struct ocre_ipc_response *response)
{
	int ret = 0;
	int pair[2];
	char ready;

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) {
		perror("socketpair");
		return -1;
	}

	pid_t pid = ocre_process_start(connection->workdir, request->id, entry, connection->lock, pair[1]);

	/* Now only the process has the lock, and the other end of the socket */

	ocre_store_close(entry);
	close(pair[1]);

	if (pid > 0 && read(pair[0], &ready, 1) == 1) {
		ret = ocre_ipc_exchange(pair[0], request, fds, fd_count, response);
	} else {
		fprintf(stderr, "Failed to start container '%s'\n", request->id);
		response->result = -1;
	}

	close(pair[0]);

	return ret;
}

/* Serve a request for a container that is not running */
static void serve(const struct connection *connection, const struct store_entry *entry,
		  const struct ocre_ipc_request *request, struct ocre_ipc_response *response)
{
	int exit_status = 0;
	struct ocre_container_config config;
	bool started = !ocre_store_read_status(entry, &exit_status);

	switch (request->command) {
		case OCRE_IPC_GET_CONTAINER:
			break;
		case OCRE_IPC_REMOVE_CONTAINER:
			response->result = ocre_store_remove(connection->containers_dir, request->id);
			break;
		case OCRE_IPC_CONTAINER_GET_STATUS:
			response->result = started ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_CREATED;
			break;
		case OCRE_IPC_CONTAINER_WAIT:
			response->error = started ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED;

			/* It did not end by itself */

			response->result = exit_status == STORE_STATUS_UNKNOWN ? OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)
									       : exit_status;
			break;
		case OCRE_IPC_CONTAINER_GET_IMAGE:
		case OCRE_IPC_CONTAINER_IS_DETACHED:
			if (ocre_store_read_config(entry, &config)) {
				response->error = OCRE_IPC_ERROR_FAILED;
			} else if (request->command == OCRE_IPC_CONTAINER_IS_DETACHED) {
				response->result = config.detached;
			} else {
				response->string = config.image;
				config.image = NULL;
			}

			ocre_container_config_clear(&config);
			break;
		default:
			/* Nothing else is possible if it is not running */

			response->result = -1;
			break;
	}
}

int ocre_connection_call(struct connection *connection, const struct ocre_ipc_request *request, const int *fds,
			 size_t fd_count, struct ocre_ipc_response *response)
{
	int s;
	int ret = 0;
	struct store_entry entry;

	*response = (struct ocre_ipc_response){.command = request->command};

	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			create(connection, request, response);
			return 0;
		case OCRE_IPC_GET_CONTAINER_COUNT:
		case OCRE_IPC_GET_CONTAINERS:
			list(connection, request, response);
			return 0;
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			response->string = strdup(connection->workdir);
			return 0;
		default:
			break;
	}

	/* If the process ends before it responds, maybe because of a crash, then the result is in the files */

	for (int i = 0; i < 2; i++) {
		response->error = find(connection, request, &entry, &s);
		if (response->error) {
			return 0;
		}

		if (s < 0) {
			break;
		}

		ret = ocre_ipc_exchange(s, request, fds, fd_count, response);
		close(s);
		ocre_store_close(&entry);

		if (!ret) {
			return 0;
		}

		ocre_ipc_response_clear(response);
		*response = (struct ocre_ipc_response){.command = request->command};
	}

	if (s >= 0) {
		return -1;
	}

	ret = 0;

	if (request->command == OCRE_IPC_CONTAINER_START) {
		ret = start(connection, &entry, request, fds, fd_count, response);
	} else {
		serve(connection, &entry, request, response);
	}

	ocre_store_close(&entry);

	return ret;
}
