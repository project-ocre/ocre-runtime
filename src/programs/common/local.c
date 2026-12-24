/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
#include "../../ocre/util/unique_random_id.h"
#include "../daemon/ocred/server.h"

#include "local.h"
#include "process.h"
#include "restart.h"
#include "store.h"
#include "supervisor.h"

/* How long to wait for a process that is starting or ending */
#define RETRY_INTERVAL_US 2000
#define RETRY_COUNT	  (30 * 1000000 / RETRY_INTERVAL_US)

struct local {
	char *workdir;
	char *containers_dir;
	int lock;
};

struct local *ocre_local_open(const char *workdir, bool shared)
{
	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
	}

	struct local *local = calloc(1, sizeof(struct local));
	if (!local) {
		fprintf(stderr, "Failed to allocate memory for the working directory\n");
		return NULL;
	}

	local->lock = -1;

	if (ocre_populate_context_workdir(workdir)) {
		goto error;
	}

	local->workdir = realpath(workdir, NULL);
	if (!local->workdir) {
		fprintf(stderr, "Failed to get the path of '%s': %s\n", workdir, strerror(errno));
		goto error;
	}

	local->containers_dir = ocre_store_path(local->workdir, "containers");
	if (!local->containers_dir) {
		goto error;
	}

	local->lock = ocre_platform_lock_directory(local->workdir, shared);
	if (local->lock < 0) {
		fprintf(stderr, "Failed to lock working directory '%s': %s\n", workdir,
			errno == EBUSY ? "it is in use by a daemon or by another program" : strerror(errno));
		goto error;
	}

	if (!shared) {
		/* If this fails, the containers can still be used */

		ocre_delete_container_workdirs(local->workdir);
	}

	return local;

error:
	ocre_local_close(local);

	return NULL;
}

void ocre_local_unlock(struct local *local)
{
	ocre_platform_unlock_directory(local->lock);
	local->lock = -1;
}

void ocre_local_close(struct local *local)
{
	ocre_local_unlock(local);
	free(local->containers_dir);
	free(local->workdir);
	free(local);
}

/* Create the directory of a container. This claims the ID, so it is the only thing that must be atomic. */
static char *create_directory(const struct local *local, const char *id, char random_id[OCRE_RANDOM_ID_SIZE])
{
	for (int i = 0; i < OCRE_RANDOM_ID_TRIES; i++) {
		if (!id && ocre_util_generate_random_id(random_id)) {
			break;
		}

		char *path = ocre_store_path(local->containers_dir, id ? id : random_id);
		if (!path || !mkdir(path, 0700)) {
			return path;
		}

		if (id || errno != EEXIST) {
			struct store_entry entry;
			int error = errno;

			if (error == EEXIST && !ocre_store_open(local->containers_dir, id, &entry)) {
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

static void create(const struct local *local, const struct ocre_ipc_request *request,
		   struct ocre_ipc_response *response)
{
	char random_id[OCRE_RANDOM_ID_SIZE];
	const char *id = request->id ? request->id : random_id;
	const struct ocre_container_config config = ocred_get_config(request);

	response->error = OCRE_IPC_ERROR_FAILED;

	if (ocre_util_check_names(request->image, request->id)) {
		return;
	}

	if (ocre_util_string_array_lookup((const char **)request->capabilities, "ocre:api")) {
		fprintf(stderr, "The 'ocre:api' capability needs all the containers to be in the same process, but "
				"here each one has its own\n");
		return;
	}

	struct restart restart;

	if (ocre_restart_parse(request->restart, &restart)) {
		fprintf(stderr,
			"Invalid restart policy '%s'. Valid are 'no', 'on-failure[:MAX_RETRIES]', 'always' and "
			"'unless-stopped'\n",
			request->restart);
		return;
	}

	if (restart.policy != RESTART_NO && (!request->detached || request->auto_remove)) {
		fprintf(stderr,
			"Only a detached container that is not automatically removed can have a restart policy\n");
		return;
	}

	char *dir = create_directory(local, request->id, random_id);
	if (!dir) {
		return;
	}

	response->string = strdup(id);

	if (response->string && !ocre_process_check(local->workdir, id, &config) &&
	    !ocre_store_write_config(dir, &config)) {
		response->error = OCRE_IPC_OK;
	} else {
		free(response->string);
		response->string = NULL;

		if (ocre_util_remove_container_directory(dir)) {
			fprintf(stderr, "Failed to remove '%s'\n", dir);
		}
	}

	free(dir);
}

/* Check if the container is still running. If not, its process is about to end. */
static bool is_running(int s, char *id)
{
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_GET_STATUS, .id = id};

	bool running =
		!ocre_ipc_exchange(s, &request, NULL, 0, -1, &response) && !response.error &&
		(response.result == OCRE_CONTAINER_STATUS_RUNNING || response.result == OCRE_CONTAINER_STATUS_PAUSED);

	ocre_ipc_response_clear(&response);

	return running;
}

static int connect_process(const struct store_entry *entry)
{
	char control[64];

	/* The path of a socket is limited to 107 characters, so do not use the one of the working directory */

	snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry->dir);

	return ocre_ipc_connect(control);
}

/* Nobody has removed the container if its process crashed, or if the system restarted. The caller has the lock, so
 * there is no process now. Returns true if it was removed.
 */
static bool remove_abandoned(const struct local *local, const char *id, const struct store_entry *entry)
{
	int exit_status;
	bool removed = false;
	struct ocre_container_config config;

	if (ocre_store_read_status(entry, &exit_status) || exit_status != STORE_STATUS_UNKNOWN) {
		return false;
	}

	if (!ocre_store_read_config(entry, &config) && config.auto_remove && !ocre_store_lock(entry, true)) {
		removed = !ocre_store_remove(local->containers_dir, id);
	}

	ocre_container_config_clear(&config);

	return removed;
}

/* Either connect to the process of a container, or make sure that there is none, by getting the lock */
static enum ocre_ipc_error find(const struct local *local, const struct ocre_ipc_request *request, bool keep_abandoned,
				struct store_entry *entry, int *s)
{
	/* The process of a container never gets these */

	const bool exclusive =
		request->command == OCRE_IPC_CONTAINER_START || request->command == OCRE_IPC_REMOVE_CONTAINER;

	for (int i = 0; i < RETRY_COUNT; i++) {
		*s = -1;

		if (!request->id || ocre_store_open(local->containers_dir, request->id, entry)) {
			return OCRE_IPC_ERROR_NOT_FOUND;
		}

		if (!ocre_store_lock(entry, exclusive)) {
			if (!keep_abandoned && remove_abandoned(local, request->id, entry)) {
				ocre_store_close(entry);
				return OCRE_IPC_ERROR_NOT_FOUND;
			}

			return OCRE_IPC_OK;
		}

		*s = connect_process(entry);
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

static void list(const struct local *local, const struct ocre_ipc_request *request, struct ocre_ipc_response *response)
{
	char **ids;
	int count = 0;

	int total = ocre_store_list(local->containers_dir, &ids);
	if (total < 0) {
		response->error = OCRE_IPC_ERROR_FAILED;
		return;
	}

	for (int i = 0; i < total; i++) {
		struct store_entry entry;
		bool removed = false;

		if (!ocre_store_open(local->containers_dir, ids[i], &entry)) {
			removed = !ocre_store_lock(&entry, false) && remove_abandoned(local, ids[i], &entry);
			ocre_store_close(&entry);
		}

		if (removed) {
			free(ids[i]);
		} else {
			ids[count++] = ids[i];
		}
	}

	ids[count] = NULL;
	response->result = count;

	if (request->command == OCRE_IPC_GET_CONTAINER_COUNT) {
		ocre_ipc_strings_free(ids);
		return;
	}

	/* Only as many as requested */

	for (int i = request->max_size > 0 ? request->max_size : 0; i < count; i++) {
		free(ids[i]);
		ids[i] = NULL;
		response->result--;
	}

	response->strings = ids;
}

/* Start the process of a container, and send the request to it */
static int start(const struct local *local, struct store_entry *entry, const struct ocre_ipc_request *request,
		 const int *fds, size_t fd_count, int client, struct ocre_ipc_response *response)
{
	int ret = 0;
	int pair[2];
	char ready;

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) {
		perror("socketpair");
		return -1;
	}

	pid_t pid = ocre_process_start(local->workdir, request->id, entry, pair[1]);

	/* Now only the process has the lock, and the other end of the socket */

	ocre_store_close(entry);
	close(pair[1]);

	if (pid > 0 && read(pair[0], &ready, 1) == 1) {
		ret = ocre_ipc_exchange(pair[0], request, fds, fd_count, client, response);
	} else {
		fprintf(stderr, "Failed to start container '%s'\n", request->id);
		response->result = -1;
	}

	close(pair[0]);

	return ret;
}

/* Who is in charge of a container that starts again when it exits */
struct supervised {
	const struct local *local;
	char *id;
	char name[SUPERVISOR_NAME_SIZE];
};

/* This is called by the supervisor */
static int start_again(void *arg)
{
	struct store_entry entry;
	struct ocre_ipc_response response = {0};
	const struct supervised *supervised = arg;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_START, .id = supervised->id};

	/* It is detached, so these are not used */

	const int fds[OCRE_IPC_STDIO_COUNT] = {STDIN_FILENO, STDIN_FILENO, STDIN_FILENO};

	if (ocre_store_open(supervised->local->containers_dir, supervised->id, &entry)) {
		return 1;
	}

	/* Others can have the lock for a moment, only to read something */

	while (ocre_store_lock(&entry, true)) {
		if (!ocre_store_is_supervisor(&entry, supervised->name)) {
			ocre_store_close(&entry);
			return 1;
		}

		usleep(RETRY_INTERVAL_US);
	}

	if (!ocre_store_is_supervisor(&entry, supervised->name)) {
		ocre_store_close(&entry);
		return 1;
	}

	int rc = start(supervised->local, &entry, &request, fds, OCRE_IPC_STDIO_COUNT, -1, &response);
	if (!rc) {
		rc = response.error || response.result ? -1 : 0;
	}

	ocre_store_close(&entry);
	ocre_ipc_response_clear(&response);

	return rc ? -1 : 0;
}

/* The user starts a container. From now on, its supervisor does it, if it has one. */
static int start_first(const struct local *local, struct store_entry *entry, const struct ocre_ipc_request *request,
		       const int *fds, size_t fd_count, int client, struct ocre_ipc_response *response)
{
	struct restart restart;
	struct ocre_container_config config;
	struct supervised supervised = {.local = local, .id = request->id};

	int rc = ocre_store_read_config(entry, &config) || ocre_restart_parse(config.restart, &restart);

	ocre_container_config_clear(&config);

	if (rc) {
		response->error = OCRE_IPC_ERROR_FAILED;
		return 0;
	}

	/* If there is another supervisor, which is waiting to start the container, it is not in charge anymore */

	ocre_store_clear_supervisor(entry);
	unlinkat(entry->dir, STORE_LOG_FILE, 0);

	if (restart.policy == RESTART_NO) {
		return start(local, entry, request, fds, fd_count, client, response);
	}

	/* Do this before the user can stop the container */

	ocre_supervisor_set_name(supervised.name);

	if (ocre_store_set_supervisor(entry, supervised.name)) {
		response->error = OCRE_IPC_ERROR_FAILED;
		return 0;
	}

	rc = start(local, entry, request, fds, fd_count, client, response);

	if (rc || response->error || response->result) {
		ocre_supervisor_give_up(local->containers_dir, request->id, supervised.name);
	} else if (ocre_supervisor_start(local->containers_dir, request->id, supervised.name, &restart, start_again,
					 &supervised)) {
		fprintf(stderr, "Container '%s' is running, but it will not start again when it exits\n", request->id);
	}

	return rc;
}

/* Serve a request for a container that is not running */
static void serve(const struct local *local, const struct store_entry *entry, const struct ocre_ipc_request *request,
		  struct ocre_ipc_response *response)
{
	int exit_status = 0;
	struct ocre_container_config config;
	bool started = !ocre_store_read_status(entry, &exit_status);

	switch (request->command) {
		case OCRE_IPC_GET_CONTAINER:
			break;
		case OCRE_IPC_REMOVE_CONTAINER:
			response->result = ocre_store_remove(local->containers_dir, request->id);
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

static int call(struct local *local, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		int client, struct ocre_ipc_response *response)
{
	int s;
	int ret = 0;
	struct store_entry entry;

	*response = (struct ocre_ipc_response){.command = request->command};

	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			create(local, request, response);
			return 0;
		case OCRE_IPC_GET_CONTAINER_COUNT:
		case OCRE_IPC_GET_CONTAINERS:
			list(local, request, response);
			return 0;
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			response->string = strdup(local->workdir);
			return 0;
		default:
			break;
	}

	/* If the process ends before it responds, maybe because of a crash, then the result is in the files. In this
	 * case, do not remove the container before getting it.
	 */

	for (int i = 0; i < 2; i++) {
		response->error = find(local, request, i > 0, &entry, &s);
		if (response->error) {
			return 0;
		}

		if (s < 0) {
			break;
		}

		ret = ocre_ipc_exchange(s, request, fds, fd_count, client, response);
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
		ret = start_first(local, &entry, request, fds, fd_count, client, response);
	} else {
		serve(local, &entry, request, response);
	}

	ocre_store_close(&entry);

	return ret;
}

/* Kill a container that has a supervisor. It can be starting or exiting at any moment, without the user knowing it, so
 * keep trying until there is no process. Returns false if there is no supervisor.
 */
static bool kill_supervised(const struct local *local, const struct ocre_ipc_request *request,
			    struct ocre_ipc_response *response)
{
	bool killed = false;
	struct store_entry entry;

	if (!request->id || ocre_store_open(local->containers_dir, request->id, &entry)) {
		return false;
	}

	/* From now on, it does not start again */

	if (ocre_store_clear_supervisor(&entry)) {
		ocre_store_close(&entry);
		return false;
	}

	for (int i = 0; i < RETRY_COUNT && !killed; i++) {
		if (!ocre_store_lock(&entry, false)) {
			killed = true;
			break;
		}

		int s = connect_process(&entry);
		if (s >= 0) {
			killed = !ocre_ipc_exchange(s, request, NULL, 0, -1, response) && !response->error &&
				 !response->result;
			ocre_ipc_response_clear(response);
			close(s);
		}

		if (!killed) {
			usleep(RETRY_INTERVAL_US);
		}
	}

	ocre_store_close(&entry);

	*response = (struct ocre_ipc_response){.command = request->command, .result = killed ? 0 : -1};

	return true;
}

int ocre_local_call(struct local *local, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		    int client, struct ocre_ipc_response *response)
{
	if (request->command == OCRE_IPC_CONTAINER_KILL && kill_supervised(local, request, response)) {
		return 0;
	}

	return call(local, request, fds, fd_count, client, response);
}

bool ocre_local_shut_down(struct local *local, const char *id)
{
	struct store_entry entry;
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_KILL, .id = (char *)id};

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		return false;
	}

	/* The file stays, to know that the user wants it to be running */

	if (!ocre_store_is_supervisor(&entry, "") && !ocre_store_clear_supervisor(&entry)) {
		ocre_store_set_supervisor(&entry, "");
	}

	/* This also finds a process that is not ready for requests yet */

	bool running = ocre_store_lock(&entry, false);

	ocre_store_close(&entry);

	if (running) {
		call(local, &request, NULL, 0, -1, &response);
		ocre_ipc_response_clear(&response);
	}

	return running;
}

pid_t ocre_local_get_process(struct local *local, const char *id)
{
	pid_t pid = -1;
	struct ucred peer;
	struct store_entry entry;
	socklen_t len = sizeof(peer);

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		return -1;
	}

	int s = connect_process(&entry);
	if (s >= 0) {
		if (!getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len)) {
			pid = peer.pid;
		}

		close(s);
	}

	ocre_store_close(&entry);

	return pid;
}
